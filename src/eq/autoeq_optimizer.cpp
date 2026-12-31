#include "hearGOD/autoeq_optimizer.h"
#include "hearGOD/eq_graph_lut.h"
#include "hearGOD/output_limiter.h"
#include <algorithm>
#include <cmath>
#include <iomanip>
#include <numbers>
#include <sstream>

namespace hearGOD {

namespace {

constexpr int kEvalGridSize = 128;
constexpr int kPreampScanSize = 512;

std::vector<float> buildLogGrid(float fMin, float fMax, int count)
{
    std::vector<float> grid(static_cast<size_t>(count));
    if (count <= 1) {
        if (count == 1) grid[0] = fMin;
        return grid;
    }
    const float ratio = fMax / fMin;
    const float invDenom = 1.0f / static_cast<float>(count - 1);
    for (int i = 0; i < count; ++i)
        grid[static_cast<size_t>(i)] = fMin * std::pow(ratio, static_cast<float>(i) * invDenom);
    return grid;
}

FRCurve cleanAndSortCurve(const FRCurve& input)
{
    FRCurve out;
    out.reserve(input.size());
    for (const auto& pt : input) {
        if (!isNonFiniteBits(pt.first) && !isNonFiniteBits(pt.second) && pt.first > 0.0f)
            out.push_back(pt);
    }
    std::sort(out.begin(), out.end(),
              [](const auto& a, const auto& b) { return a.first < b.first; });
    return out;
}

void evalFilterOnGrid(const PEQFilter& f, float sr, const std::vector<float>& grid,
                      std::vector<float>& out)
{
    const BiquadCoeff c = makeBiquad(f.type, f.freqHz, f.gainDb, f.Q, sr);
    out.resize(grid.size());
    for (size_t i = 0; i < grid.size(); ++i)
        out[i] = biquadMagnitudeDb(c, grid[i], sr);
}

double weightedMse(const std::vector<float>& base, const std::vector<float>& cand,
                   const std::vector<float>& desired, const std::vector<float>& weights,
                   const std::vector<float>& grid, bool tameHighTreble, float maxHighBoostDb)
{
    double sum = 0.0;
    double midSum = 0.0;
    int midCnt = 0;
    for (size_t i = 0; i < desired.size(); ++i) {
        const float net = base[i] + cand[i];
        const double err = static_cast<double>(net - desired[i]);
        sum += static_cast<double>(weights[i]) * err * err;
        if (grid[i] >= 300.0f && grid[i] <= 3000.0f) {
            midSum += static_cast<double>(net);
            ++midCnt;
        }
    }
    if (tameHighTreble) {
        const float midMean = (midCnt > 0) ? static_cast<float>(midSum / midCnt) : 0.0f;
        for (size_t i = 0; i < desired.size(); ++i) {
            if (grid[i] >= 10200.0f) {
                const float excess = (base[i] + cand[i]) - midMean - maxHighBoostDb;
                if (excess > 0.0f)
                    sum += 250.0 * static_cast<double>(excess) * static_cast<double>(excess);
            }
        }
    }
    return sum;
}

struct FilterBounds {
    float minFreq;
    float maxFreq;
    float minQ;
    float maxQ;
    float maxGainDb;
    bool  tameHighTreble;
    float maxHighBoostDb;
    float maxHighQ;
    bool  is5128Rig;
};

float smoothingSigmaOct(float freqHz, bool is5128Rig) noexcept
{
    if (freqHz <= 2000.0f) return 0.04f;
    if (freqHz <= 8000.0f) {
        const float t = (std::log2(freqHz) - std::log2(2000.0f))
                      / (std::log2(8000.0f) - std::log2(2000.0f));
        return 0.04f + t * (0.11f - 0.04f);
    }
    const float maxSigma = is5128Rig ? 0.16f : 0.24f;
    const float t = std::clamp(
        (std::log2(freqHz) - std::log2(8000.0f)) / (std::log2(16000.0f) - std::log2(8000.0f)),
        0.0f, 1.0f);
    return 0.11f + t * (maxSigma - 0.11f);
}

std::vector<float> smoothOnLogGrid(const std::vector<float>& vals, const std::vector<float>& grid,
                                   bool is5128Rig)
{
    const size_t n = vals.size();
    std::vector<float> logF(n);
    for (size_t i = 0; i < n; ++i)
        logF[i] = std::log2(grid[i]);

    std::vector<float> out(n);
    for (size_t i = 0; i < n; ++i) {
        const float sigma = smoothingSigmaOct(grid[i], is5128Rig);
        const float invTwoSigSq = 0.5f / (sigma * sigma);
        double wSum = 0.0;
        double vSum = 0.0;
        for (size_t j = 0; j < n; ++j) {
            const float d = logF[j] - logF[i];
            if (std::abs(d) > 3.2f * sigma) continue;
            const double w = std::exp(-static_cast<double>(d * d * invTwoSigSq));
            wSum += w;
            vSum += w * static_cast<double>(vals[j]);
        }
        out[i] = (wSum > 0.0) ? static_cast<float>(vSum / wSum) : vals[i];
    }
    return out;
}

float perceptualWeight(float freqHz, float minFreq, float maxFreq, bool tameHighTreble) noexcept
{
    if (freqHz < minFreq || freqHz > maxFreq) return 0.10f;
    if (!tameHighTreble || freqHz <= 7000.0f) return 1.0f;
    if (freqHz <= 10000.0f) {
        const float t = (freqHz - 7000.0f) / 3000.0f;
        return 1.0f - t * (1.0f - 0.42f);
    }
    if (freqHz <= 12500.0f) {
        const float t = (freqHz - 10000.0f) / 2500.0f;
        return 0.42f - t * (0.42f - 0.14f);
    }
    const float t = std::clamp((freqHz - 12500.0f) / 3500.0f, 0.0f, 1.0f);
    return 0.14f - t * (0.14f - 0.04f);
}

void optimizeSingleFilter(PEQFilter& f,
                          const std::vector<float>& baseResp,
                          const std::vector<float>& desired,
                          const std::vector<float>& weights,
                          const std::vector<float>& grid,
                          float sr,
                          const FilterBounds& bounds,
                          std::vector<float>& bestResp,
                          double& bestLoss)
{
    std::vector<float> trialResp(grid.size());
    evalFilterOnGrid(f, sr, grid, bestResp);
    bestLoss = weightedMse(baseResp, bestResp, desired, weights,
                           grid, bounds.tameHighTreble, bounds.maxHighBoostDb);

    auto tryCandidate = [&](float fc, float gain, float q) {
        fc = std::clamp(fc, bounds.minFreq, bounds.maxFreq);
        float effMaxPosGain = bounds.maxGainDb;
        float effMaxQ       = bounds.maxQ;
        if (f.type == FilterType::PEAK && fc < 250.0f) {
            effMaxQ = std::min(effMaxQ, (fc < 80.0f) ? 1.6f : 2.6f);
        }
        if (bounds.tameHighTreble && fc > 8500.0f) {
            effMaxPosGain = std::min(effMaxPosGain, 4.5f);
            effMaxQ       = std::min(effMaxQ, bounds.maxHighQ);
        } else if (bounds.tameHighTreble && fc > 6000.0f) {
            effMaxQ       = std::min(effMaxQ, std::max(bounds.maxHighQ, 2.8f));
        }
        gain = std::clamp(gain, -bounds.maxGainDb, effMaxPosGain);
        q    = std::clamp(q, bounds.minQ, effMaxQ);
        PEQFilter cand{ f.type, fc, gain, q };
        evalFilterOnGrid(cand, sr, grid, trialResp);
        const double loss = weightedMse(baseResp, trialResp, desired, weights,
                                        grid, bounds.tameHighTreble, bounds.maxHighBoostDb);
        if (loss < bestLoss) {
            bestLoss = loss;
            f = cand;
            bestResp = trialResp;
            return true;
        }
        return false;
    };

    const float octSteps[] = { 0.5f, 0.25f, 0.125f, 0.05f, 0.02f };
    const float dbSteps[]  = { 4.0f, 2.0f, 1.0f, 0.4f, 0.15f, 0.05f };
    const float qSteps[]   = { 0.5f, 0.25f, 0.125f, 0.05f };

    // Two coordinate passes over (freq, gain, Q)
    for (int pass = 0; pass < 2; ++pass) {
        for (float step : octSteps) {
            const float mul = std::pow(2.0f, step);
            while (tryCandidate(f.freqHz * mul, f.gainDb, f.Q)) {}
            while (tryCandidate(f.freqHz / mul, f.gainDb, f.Q)) {}
        }
        for (float step : dbSteps) {
            while (tryCandidate(f.freqHz, f.gainDb + step, f.Q)) {}
            while (tryCandidate(f.freqHz, f.gainDb - step, f.Q)) {}
        }
        for (float step : qSteps) {
            const float mul = std::pow(2.0f, step);
            while (tryCandidate(f.freqHz, f.gainDb, f.Q * mul)) {}
            while (tryCandidate(f.freqHz, f.gainDb, f.Q / mul)) {}
        }
    }
}

float estimatePeakQ(const std::vector<float>& residual, const std::vector<float>& grid,
                    size_t peakIdx, float minQ, float maxQ)
{
    const float peakVal = std::abs(residual[peakIdx]);
    if (peakVal < 1e-4f) return std::clamp(1.41f, minQ, maxQ);

    const float halfVal = 0.5f * peakVal;
    const bool positive = residual[peakIdx] >= 0.0f;

    size_t lo = peakIdx;
    while (lo > 0) {
        const float v = positive ? residual[lo - 1] : -residual[lo - 1];
        if (v < halfVal) break;
        --lo;
    }
    size_t hi = peakIdx;
    while (hi + 1 < grid.size()) {
        const float v = positive ? residual[hi + 1] : -residual[hi + 1];
        if (v < halfVal) break;
        ++hi;
    }

    const float fLo = grid[lo];
    const float fHi = grid[hi];
    const float bwOct = (fHi > fLo * 1.05f) ? std::log2(fHi / fLo) : 0.35f;
    const float qEst = 1.4f / std::max(bwOct, 0.2f);
    return std::clamp(qEst, minQ, maxQ);
}

const char* filterTypeToken(FilterType t) noexcept
{
    switch (t) {
    case FilterType::PEAK:      return "PK";
    case FilterType::LOWSHELF:  return "LS";
    case FilterType::HIGHSHELF: return "HS";
    case FilterType::LOWPASS:   return "LP";
    case FilterType::HIGHPASS:  return "HP";
    }
    return "PK";
}

} // namespace

float biquadMagnitudeDb(const BiquadCoeff& c, float freqHz, float sr) noexcept
{
    if (freqHz <= 0.0f || sr <= 0.0f) return 0.0f;
    const double w = 2.0 * std::numbers::pi_v<double> * static_cast<double>(freqHz)
                   / static_cast<double>(sr);
    const double cosw  = std::cos(w);
    const double cos2w = std::cos(2.0 * w);
    const double sinw  = std::sin(w);
    const double sin2w = std::sin(2.0 * w);

    const double nR = static_cast<double>(c.b0)
                    + static_cast<double>(c.b1) * cosw
                    + static_cast<double>(c.b2) * cos2w;
    const double nI = -(static_cast<double>(c.b1) * sinw
                      + static_cast<double>(c.b2) * sin2w);
    const double dR = 1.0
                    + static_cast<double>(c.a1) * cosw
                    + static_cast<double>(c.a2) * cos2w;
    const double dI = -(static_cast<double>(c.a1) * sinw
                      + static_cast<double>(c.a2) * sin2w);

    const double denom = dR * dR + dI * dI;
    if (denom < 1e-18) return 0.0f;
    const double magSq = std::max((nR * nR + nI * nI) / denom, 1e-12);
    return static_cast<float>(10.0 * std::log10(magSq));
}

float presetMagnitudeDb(const PEQPreset& preset, float freqHz, float sr) noexcept
{
    float db = preset.preampDb;
    for (const auto& f : preset.filters) {
        const BiquadCoeff c = makeBiquad(f.type, f.freqHz, f.gainDb, f.Q, sr);
        db += biquadMagnitudeDb(c, freqHz, sr);
    }
    return db;
}

FRCurve parseFRText(std::string_view text)
{
    FRCurve points;
    size_t start = 0;
    while (start < text.size()) {
        size_t end = text.find('\n', start);
        if (end == std::string_view::npos) end = text.size();
        std::string line(text.substr(start, end - start));
        start = end + 1;

        size_t a = line.find_first_not_of(" \t\r\n");
        if (a == std::string::npos) continue;
        size_t b = line.find_last_not_of(" \t\r\n");
        line = line.substr(a, b - a + 1);
        if (line.empty() || line[0] == '#' || line[0] == '*') continue;
        if (line[0] >= 'A' && line[0] <= 'z') continue;

        for (char& ch : line) {
            if (ch == ',') ch = ' ';
        }
        std::istringstream ss(line);
        float freq = 0.0f;
        float db = 0.0f;
        if ((ss >> freq >> db) && freq > 0.0f)
            points.emplace_back(freq, db);
    }
    return points;
}

PEQPreset optimizePEQ(const FRCurve& rawFR, const FRCurve& target,
                      const AutoEQOptions& opts)
{
    const auto rawSorted = cleanAndSortCurve(rawFR);
    const auto tgtSorted = cleanAndSortCurve(target);
    if (rawSorted.empty() || tgtSorted.empty() || opts.maxFilters <= 0)
        return {};

    const float sr       = (opts.sampleRate > 1000.0f) ? opts.sampleRate : 48000.0f;
    const float nyqLimit = 0.49f * sr;
    const float evalMaxF = std::min(20000.0f, nyqLimit);
    const float minFreq  = std::clamp(opts.minFreq, 10.0f, evalMaxF * 0.9f);
    const float maxFreq  = std::clamp(opts.maxFreq, minFreq * 1.1f, evalMaxF);
    const float minQ     = std::max(0.1f, opts.minQ);
    const float maxQ     = std::max(minQ, opts.maxQ);
    const float maxGain  = std::max(0.5f, opts.maxGainDb);

    const auto grid = buildLogGrid(20.0f, evalMaxF, kEvalGridSize);

    const bool is5128 = (opts.measurementRig.find("5128") != std::string::npos);
    const float maxHighBoost = is5128
        ? std::max(opts.maxHighBoostDb, 5.5f)
        : std::max(0.5f, opts.maxHighBoostDb);

    const FilterBounds bounds{
        minFreq,
        maxFreq,
        minQ,
        maxQ,
        maxGain,
        opts.tameHighTreble,
        maxHighBoost,
        std::max(minQ, opts.maxHighQ),
        is5128
    };

    std::vector<float> desired(kEvalGridSize);
    std::vector<float> weights(kEvalGridSize);

    for (int i = 0; i < kEvalGridSize; ++i) {
        const float f = grid[static_cast<size_t>(i)];
        desired[static_cast<size_t>(i)] =
            interpolateLogFreq(tgtSorted, f) - interpolateLogFreq(rawSorted, f);
        weights[static_cast<size_t>(i)] =
            perceptualWeight(f, minFreq, maxFreq, opts.tameHighTreble);
    }

    if (opts.smoothCurves)
        desired = smoothOnLogGrid(desired, grid, is5128);

    double midSum = 0.0;
    int midCount  = 0;
    double allSum = 0.0;
    for (int i = 0; i < kEvalGridSize; ++i) {
        const float f = grid[static_cast<size_t>(i)];
        allSum += desired[static_cast<size_t>(i)];
        if (f >= 300.0f && f <= 3000.0f) {
            midSum += desired[static_cast<size_t>(i)];
            ++midCount;
        }
    }

    const float offset = static_cast<float>(
        (midCount > 0) ? (midSum / midCount) : (allSum / kEvalGridSize));
    for (int i = 0; i < kEvalGridSize; ++i) {
        desired[static_cast<size_t>(i)] -= offset;
        if (opts.tameHighTreble && grid[static_cast<size_t>(i)] > 10500.0f) {
            const float maxPos = bounds.maxHighBoostDb;
            if (desired[static_cast<size_t>(i)] > maxPos)
                desired[static_cast<size_t>(i)] = maxPos;
        }
    }

    std::vector<PEQFilter> filters;
    std::vector<std::vector<float>> filterResps;
    std::vector<float> totalResp(kEvalGridSize, 0.0f);
    std::vector<float> residual(kEvalGridSize);

    auto rebuildTotal = [&]() {
        std::fill(totalResp.begin(), totalResp.end(), 0.0f);
        for (const auto& r : filterResps) {
            for (int i = 0; i < kEvalGridSize; ++i)
                totalResp[static_cast<size_t>(i)] += r[static_cast<size_t>(i)];
        }
    };

    auto runCoordinateSweeps = [&](int sweeps) {
        std::vector<float> base(kEvalGridSize);
        for (int s = 0; s < sweeps; ++s) {
            for (size_t k = 0; k < filters.size(); ++k) {
                for (int i = 0; i < kEvalGridSize; ++i)
                    base[static_cast<size_t>(i)] =
                        totalResp[static_cast<size_t>(i)] - filterResps[k][static_cast<size_t>(i)];

                double loss = 0.0;
                optimizeSingleFilter(filters[k], base, desired, weights, grid, sr,
                                     bounds, filterResps[k], loss);

                for (int i = 0; i < kEvalGridSize; ++i)
                    totalResp[static_cast<size_t>(i)] =
                        base[static_cast<size_t>(i)] + filterResps[k][static_cast<size_t>(i)];
            }
        }
    };

    // Greedy filter placement with optional LowShelf / HighShelf on first two slots
    for (int step = 0; step < opts.maxFilters; ++step) {
        size_t bestIdx = 0;
        float bestWeightedErr = -1.0f;
        for (int i = 0; i < kEvalGridSize; ++i) {
            const float f = grid[static_cast<size_t>(i)];
            const float r = desired[static_cast<size_t>(i)] - totalResp[static_cast<size_t>(i)];
            residual[static_cast<size_t>(i)] = r;
            if (f > 6000.0f) {
                bool tooClose = false;
                for (const auto& existing : filters) {
                    if (existing.type == FilterType::PEAK &&
                        std::abs(std::log2(f / existing.freqHz)) < 0.20f) {
                        tooClose = true;
                        break;
                    }
                }
                if (tooClose) continue;
            }
            const float score = weights[static_cast<size_t>(i)] * std::abs(r);
            if (f >= minFreq && f <= maxFreq && score > bestWeightedErr) {
                bestWeightedErr = score;
                bestIdx = static_cast<size_t>(i);
            }
        }
        if (bestWeightedErr < 0.04f) break;

        const float candFreq = std::clamp(grid[bestIdx], minFreq, maxFreq);
        const float candMaxPosGain = (opts.tameHighTreble && candFreq > 8500.0f)
            ? std::min(maxGain, 4.5f) : maxGain;
        float candMaxQ = (opts.tameHighTreble && candFreq > 8500.0f)
            ? std::min(maxQ, bounds.maxHighQ) : maxQ;
        if (candFreq < 250.0f)
            candMaxQ = std::min(candMaxQ, (candFreq < 80.0f) ? 1.6f : 2.6f);
        const float initQ = estimatePeakQ(residual, grid, bestIdx, minQ, candMaxQ);
        PEQFilter bestCand{
            FilterType::PEAK,
            candFreq,
            std::clamp(residual[bestIdx], -maxGain, candMaxPosGain),
            initQ
        };
        std::vector<float> bestResp;
        double bestLoss = 0.0;
        optimizeSingleFilter(bestCand, totalResp, desired, weights, grid, sr,
                             bounds, bestResp, bestLoss);

        auto tryShelf = [&](FilterType shelfType, float initFc, float fLoBand, float fHiBand) {
            double bandSum = 0.0;
            int bandCnt = 0;
            for (int i = 0; i < kEvalGridSize; ++i) {
                const float f = grid[static_cast<size_t>(i)];
                if (f >= fLoBand && f <= fHiBand) {
                    bandSum += residual[static_cast<size_t>(i)];
                    ++bandCnt;
                }
            }
            if (bandCnt == 0) return;
            const float shelfMaxPos = (opts.tameHighTreble && initFc > 10500.0f)
                ? std::min(maxGain, bounds.maxHighBoostDb) : maxGain;
            const float initG = std::clamp(static_cast<float>(bandSum / bandCnt),
                                           -maxGain, shelfMaxPos);
            PEQFilter shelfCand{
                shelfType,
                std::clamp(initFc, minFreq, maxFreq),
                initG,
                std::clamp(0.707f, minQ, maxQ)
            };
            std::vector<float> shelfResp;
            double shelfLoss = 0.0;
            optimizeSingleFilter(shelfCand, totalResp, desired, weights, grid, sr,
                                 bounds, shelfResp, shelfLoss);
            if (shelfLoss < bestLoss) {
                bestLoss = shelfLoss;
                bestCand = shelfCand;
                bestResp = std::move(shelfResp);
            }
        };

        auto hasFilterType = [&](FilterType t) {
            return std::any_of(filters.begin(), filters.end(),
                               [t](const PEQFilter& x) { return x.type == t; });
        };

        if (opts.maxFilters >= 3 && step < 3 && !hasFilterType(FilterType::LOWSHELF))
            tryShelf(FilterType::LOWSHELF, 105.0f, minFreq, 180.0f);
        if (opts.maxFilters >= 3 && step >= 1 && step < 4 && !hasFilterType(FilterType::HIGHSHELF))
            tryShelf(FilterType::HIGHSHELF, 7500.0f, 5000.0f, maxFreq);

        filters.push_back(bestCand);
        filterResps.push_back(std::move(bestResp));
        rebuildTotal();

        if (filters.size() > 1)
            runCoordinateSweeps(2);
    }

    // Joint coordinate-descent refinement
    if (!filters.empty())
        runCoordinateSweeps(6);

    // Prune negligible micro-filters (keep at least one if non-empty), then re-refine
    const float pruneThresh = std::max(0.05f, opts.minFilterGainDb);
    bool prunedAny = false;
    for (size_t i = filters.size(); i-- > 0;) {
        if (filters.size() > 1 && std::abs(filters[i].gainDb) < pruneThresh) {
            filters.erase(filters.begin() + static_cast<std::ptrdiff_t>(i));
            filterResps.erase(filterResps.begin() + static_cast<std::ptrdiff_t>(i));
            prunedAny = true;
        }
    }
    if (prunedAny && !filters.empty()) {
        rebuildTotal();
        runCoordinateSweeps(2);
    }

    PEQPreset preset;
    for (const auto& f : filters) {
        if (std::abs(f.gainDb) >= 0.05f)
            preset.filters.push_back(f);
    }
    std::sort(preset.filters.begin(), preset.filters.end(),
              [](const PEQFilter& a, const PEQFilter& b) { return a.freqHz < b.freqHz; });

    // Precompute coeffs once, scan 20..20000 Hz densely so net peak <= 0.0 dB
    const auto coeffs = buildCoeffs(preset, sr);
    const auto scanGrid = buildLogGrid(20.0f, evalMaxF, kPreampScanSize);
    float maxBoostDb = 0.0f;
    for (float f : scanGrid) {
        float db = 0.0f;
        for (const auto& c : coeffs)
            db += biquadMagnitudeDb(c, f, sr);
        if (db > maxBoostDb)
            maxBoostDb = db;
    }
    preset.preampDb = (maxBoostDb > 0.0f) ? -maxBoostDb : 0.0f;

    return preset;
}

std::string formatPEQ(const PEQPreset& preset, const std::string& comment)
{
    std::ostringstream os;
    os << std::fixed;

    if (!comment.empty()) {
        std::istringstream cs(comment);
        std::string line;
        while (std::getline(cs, line)) {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            os << "# " << line << "\n";
        }
    }

    os << "Preamp: " << std::setprecision(3) << preset.preampDb << " dB\n";

    for (size_t i = 0; i < preset.filters.size(); ++i) {
        const auto& f = preset.filters[i];
        os << "Filter " << (i + 1) << ": ON " << filterTypeToken(f.type)
           << " Fc " << std::setprecision(2) << f.freqHz << " Hz";
        if (f.type != FilterType::LOWPASS && f.type != FilterType::HIGHPASS)
            os << " Gain " << std::setprecision(3) << f.gainDb << " dB";
        os << " Q " << std::setprecision(3) << f.Q << "\n";
    }

    return os.str();
}

float computeLoudnessMatchGainDb(const PEQPreset& ref, const PEQPreset& candidate,
                                 float sampleRate) noexcept
{
    const float sr   = (sampleRate > 1000.0f) ? sampleRate : 48000.0f;
    const float fMax = std::min(4000.0f, 0.49f * sr);
    const float fMin = std::min(200.0f, fMax * 0.5f);

    constexpr int kSamples = 128;
    const float ratio = fMax / fMin;
    const float invDenom = 1.0f / static_cast<float>(kSamples - 1);

    const auto refCoeffs  = buildCoeffs(ref, sr);
    const auto candCoeffs = buildCoeffs(candidate, sr);

    double diffSum = 0.0;
    for (int i = 0; i < kSamples; ++i) {
        const float f = fMin * std::pow(ratio, static_cast<float>(i) * invDenom);
        double refDb = ref.preampDb;
        for (const auto& c : refCoeffs)
            refDb += biquadMagnitudeDb(c, f, sr);

        double candDb = candidate.preampDb;
        for (const auto& c : candCoeffs)
            candDb += biquadMagnitudeDb(c, f, sr);

        diffSum += (refDb - candDb);
    }

    return static_cast<float>(diffSum / static_cast<double>(kSamples));
}

} // namespace hearGOD
