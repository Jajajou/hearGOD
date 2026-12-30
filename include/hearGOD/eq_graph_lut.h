#pragma once

#include <algorithm>
#include <cmath>
#include <iterator>
#include <utility>
#include <vector>

namespace hearGOD {

// Precompute log-spaced pixel -> frequency (20 Hz .. 20 kHz) LUT.
inline std::vector<float> buildFreqLut(int width)
{
    if (width <= 0)
        return {};

    std::vector<float> lut(static_cast<size_t>(width));
    if (width == 1) {
        lut[0] = 20.0f;
        return lut;
    }

    constexpr float kLo = 20.0f;
    constexpr float kRatio = 1000.0f; // 20000 / 20
    const float invDenom = 1.0f / static_cast<float>(width - 1);
    for (int x = 0; x < width; ++x)
        lut[static_cast<size_t>(x)] = kLo * std::pow(kRatio, static_cast<float>(x) * invDenom);
    return lut;
}

// Precompute pixel -> integer FFT bin index (-1 if above Nyquist).
inline std::vector<int> buildSpecBinLut(const std::vector<float>& freqLut,
                                        float sampleRate,
                                        int specBins)
{
    std::vector<int> lut(freqLut.size(), -1);
    if (specBins <= 1)
        return lut;

    const float sr = sampleRate > 0.0f ? sampleRate : 48000.0f;
    const float nyquist = sr * 0.5f;
    const float binsPerHz = static_cast<float>(specBins) / nyquist;

    for (size_t x = 0; x < freqLut.size(); ++x) {
        const float freq = freqLut[x];
        if (freq > nyquist)
            continue;
        lut[x] = std::clamp(static_cast<int>(freq * binsPerHz), 1, specBins - 1);
    }
    return lut;
}

// Precompute pixel -> fractional FFT bin index (-1.0f if above Nyquist) for smooth bass interpolation.
inline std::vector<float> buildSpecFracBinLut(const std::vector<float>& freqLut,
                                            float sampleRate,
                                            int specBins)
{
    std::vector<float> lut(freqLut.size(), -1.0f);
    if (specBins <= 1)
        return lut;

    const float sr = sampleRate > 0.0f ? sampleRate : 48000.0f;
    const float nyquist = sr * 0.5f;
    const float binsPerHz = static_cast<float>(specBins) / nyquist;

    for (size_t x = 0; x < freqLut.size(); ++x) {
        const float freq = freqLut[x];
        if (freq > nyquist)
            continue;
        lut[x] = std::clamp(freq * binsPerHz, 1.0f, static_cast<float>(specBins - 1));
    }
    return lut;
}

// Sample smoothed spectrum magnitude (dB) at fractional FFT bin using linear interpolation.
inline float sampleSpectrumDb(const float* specDb,
                              int numBins,
                              float fracBin,
                              float floorDb) noexcept
{
    if (!specDb || numBins <= 1 || fracBin < 0.0f)
        return floorDb;

    const int b0 = std::clamp(static_cast<int>(fracBin), 1, numBins - 1);
    const int b1 = std::min(b0 + 1, numBins - 1);
    const float t = std::clamp(fracBin - static_cast<float>(b0), 0.0f, 1.0f);
    return specDb[b0] + t * (specDb[b1] - specDb[b0]);
}

// Log-frequency linear-dB interpolation on a frequency-sorted curve.
inline float interpolateLogFreq(const std::vector<std::pair<float, float>>& pts,
                                float freq) noexcept
{
    if (pts.empty()) return 0.0f;
    if (freq <= pts.front().first) return pts.front().second;
    if (freq >= pts.back().first)  return pts.back().second;

    auto it = std::lower_bound(
        pts.begin(), pts.end(), std::make_pair(freq, -1e9f),
        [](const auto& a, const auto& b) { return a.first < b.first; });

    const auto& hi = *it;
    const auto& lo = *std::prev(it);
    if (hi.first <= lo.first) return lo.second;

    const float t = (std::log(freq) - std::log(lo.first)) /
                    (std::log(hi.first) - std::log(lo.first));
    return lo.second + t * (hi.second - lo.second);
}

// Compute log-frequency average dB over [loHz, hiHz] (used to auto-align Raw FR & Target in 300 Hz - 3 kHz).
inline float computeBandMeanDb(const std::vector<std::pair<float, float>>& pts,
                               float loHz = 300.0f,
                               float hiHz = 3000.0f) noexcept
{
    if (pts.empty()) return 0.0f;
    if (pts.size() == 1 || loHz >= hiHz) return pts.front().second;

    constexpr int kSamples = 64;
    const float logLo = std::log(loHz);
    const float logHi = std::log(hiHz);
    double sum = 0.0;
    for (int i = 0; i < kSamples; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(kSamples - 1);
        const float freq = std::exp(logLo + t * (logHi - logLo));
        sum += static_cast<double>(interpolateLogFreq(pts, freq));
    }
    return static_cast<float>(sum / static_cast<double>(kSamples));
}

// Build the post-EQ response curve (rawNorm + eqMag) and re-normalize it to the
// same reference (300-3k band mean or single normFreq) so preampDb doesn't shift it off Target.
inline std::vector<std::pair<float, float>> buildAlignedResultCurve(
    const std::vector<std::pair<float, float>>& rawNorm,
    const std::vector<float>& freqLut,
    const std::vector<float>& eqMag,
    bool useBandNorm,
    float normFreq)
{
    if (rawNorm.empty() || freqLut.empty() || eqMag.empty())
        return {};

    const size_t cols = std::min(freqLut.size(), eqMag.size());
    std::vector<std::pair<float, float>> out;
    out.reserve(cols);
    for (size_t x = 0; x < cols; ++x) {
        const float f = freqLut[x];
        out.emplace_back(f, interpolateLogFreq(rawNorm, f) + eqMag[x]);
    }

    const float ref = useBandNorm
        ? computeBandMeanDb(out, 300.0f, 3000.0f)
        : interpolateLogFreq(out, normFreq);
    for (auto& p : out)
        p.second -= ref;
    return out;
}

// True if any non-DC spectrum bin rises above floorDb.
inline bool spectrumHasVisibleEnergy(const float* specDb,
                                     int numBins,
                                     float floorDb) noexcept
{
    if (!specDb || numBins <= 1)
        return false;
    for (int i = 1; i < numBins; ++i) {
        if (specDb[i] > floorDb)
            return true;
    }
    return false;
}

} // namespace hearGOD
