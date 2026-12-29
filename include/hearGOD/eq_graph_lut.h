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

// Precompute pixel -> FFT bin index (-1 if above Nyquist).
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
