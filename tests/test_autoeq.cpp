#include <gtest/gtest.h>
#include "hearGOD/autoeq_optimizer.h"
#include "hearGOD/eq_graph_lut.h"
#include "hearGOD/output_limiter.h"
#include "HearGodAudioProcessor.h"
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <vector>

using namespace hearGOD;

namespace {

std::vector<float> makeLogGrid(float fMin, float fMax, int n)
{
    std::vector<float> freqs(static_cast<size_t>(n));
    const float ratio = fMax / fMin;
    for (int i = 0; i < n; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(n - 1);
        freqs[static_cast<size_t>(i)] = fMin * std::pow(ratio, t);
    }
    return freqs;
}

FRCurve makeFlatTarget(float db = 0.0f)
{
    FRCurve c;
    for (float f : makeLogGrid(20.0f, 20000.0f, 128))
        c.emplace_back(f, db);
    return c;
}

// Compute RMS error between (raw + preset_shape - mean_300_3k) and target
// Wait: because preset.preampDb is a uniform level shift, compare shape-aligned
// (raw + preset(f) - desired_shifted) or subtract midband mean of (raw + preset - target).
double computeAlignedRmsErrorDb(const FRCurve& rawFR, const FRCurve& target,
                                const PEQPreset& preset, float sr,
                                float evalMin = 20.0f, float evalMax = 16000.0f)
{
    auto rawSorted = rawFR;
    auto tgtSorted = target;
    std::sort(rawSorted.begin(), rawSorted.end());
    std::sort(tgtSorted.begin(), tgtSorted.end());

    const auto grid = makeLogGrid(evalMin, evalMax, 128);
    std::vector<double> errs;
    errs.reserve(grid.size());

    double midSum = 0.0;
    int midCount = 0;
    for (float f : grid) {
        const double r = interpolateLogFreq(rawSorted, f);
        const double t = interpolateLogFreq(tgtSorted, f);
        const double eq = presetMagnitudeDb(preset, f, sr);
        const double diff = (r + eq) - t;
        errs.push_back(diff);
        if (f >= 300.0f && f <= 3000.0f) {
            midSum += diff;
            ++midCount;
        }
    }
    const double meanOffset = (midCount > 0) ? (midSum / midCount) : 0.0;
    double sqSum = 0.0;
    for (double d : errs) {
        const double centered = d - meanOffset;
        sqSum += centered * centered;
    }
    return std::sqrt(sqSum / static_cast<double>(errs.size()));
}

} // namespace

TEST(AutoEQOptimizer, EmptyCurvesReturnEmptyPreset)
{
    FRCurve empty;
    FRCurve flat = makeFlatTarget();
    EXPECT_TRUE(optimizePEQ(empty, flat).filters.empty());
    EXPECT_TRUE(optimizePEQ(flat, empty).filters.empty());
}

TEST(AutoEQOptimizer, ReducesErrorOver70PercentOnVShapedCurve)
{
    // Synthetic V-shaped headphone FR: +9 dB sub-bass/bass + +8 dB treble, flat mids
    FRCurve rawFR;
    for (float f : makeLogGrid(20.0f, 20000.0f, 128)) {
        const float bassBoost = 9.0f / (1.0f + std::pow(f / 140.0f, 2.0f));
        const float treblePeak = 8.0f * std::exp(-0.5f * std::pow(std::log2(f / 8500.0f) / 0.65f, 2.0f));
        rawFR.emplace_back(f, 75.0f + bassBoost + treblePeak); // arbitrary 75 dB SPL offset
    }
    FRCurve target = makeFlatTarget(0.0f);

    PEQPreset zeroPreset;
    const double initialRms = computeAlignedRmsErrorDb(rawFR, target, zeroPreset, 48000.0f);
    ASSERT_GT(initialRms, 2.0);

    AutoEQOptions opts;
    opts.maxFilters = 10;
    opts.sampleRate = 48000.0f;
    const PEQPreset eq = optimizePEQ(rawFR, target, opts);

    ASSERT_FALSE(eq.filters.empty());
    EXPECT_LE(static_cast<int>(eq.filters.size()), opts.maxFilters);

    const double finalRms = computeAlignedRmsErrorDb(rawFR, target, eq, opts.sampleRate);
    EXPECT_LT(finalRms, initialRms * 0.30)
        << "initialRms=" << initialRms << " finalRms=" << finalRms;

    // Ear safety: combined magnitude across 20..20000 Hz never exceeds 0 dB
    for (float f : makeLogGrid(20.0f, 20000.0f, 256)) {
        const float mag = presetMagnitudeDb(eq, f, opts.sampleRate);
        ASSERT_FALSE(isNonFiniteBits(mag));
        EXPECT_LE(mag, 0.05f) << "Exceeded 0 dB at " << f << " Hz";
    }
}

TEST(AutoEQOptimizer, ReducesErrorOver70PercentOnBassHeavyTreblePeakCurve)
{
    // Bass-heavy (+10 dB low end) + mid dip (-4 dB @ 2 kHz) + sharp treble peak (+9 dB @ 6.5 kHz)
    FRCurve rawFR;
    for (float f : makeLogGrid(20.0f, 20000.0f, 160)) {
        const float bass = 10.0f / (1.0f + std::pow(f / 180.0f, 2.2f));
        const float dip  = -4.0f * std::exp(-0.5f * std::pow(std::log2(f / 2000.0f) / 0.55f, 2.0f));
        const float peak =  9.0f * std::exp(-0.5f * std::pow(std::log2(f / 6500.0f) / 0.28f, 2.0f));
        rawFR.emplace_back(f, bass + dip + peak);
    }
    // Mild Harman-like downward-sloping target
    FRCurve target;
    for (float f : makeLogGrid(20.0f, 20000.0f, 160)) {
        const float bassShelf = 4.0f / (1.0f + std::pow(f / 110.0f, 2.0f));
        const float tilt      = -0.8f * std::log2(f / 1000.0f);
        target.emplace_back(f, bassShelf + tilt);
    }

    PEQPreset zeroPreset;
    const double initialRms = computeAlignedRmsErrorDb(rawFR, target, zeroPreset, 48000.0f);
    ASSERT_GT(initialRms, 2.0);

    AutoEQOptions opts;
    opts.maxFilters = 10;
    opts.sampleRate = 48000.0f;
    const PEQPreset eq = optimizePEQ(rawFR, target, opts);

    ASSERT_FALSE(eq.filters.empty());
    EXPECT_LE(static_cast<int>(eq.filters.size()), opts.maxFilters);

    const double finalRms = computeAlignedRmsErrorDb(rawFR, target, eq, opts.sampleRate);
    EXPECT_LT(finalRms, initialRms * 0.30)
        << "initialRms=" << initialRms << " finalRms=" << finalRms;

    for (float f : makeLogGrid(20.0f, 20000.0f, 256)) {
        const float mag = presetMagnitudeDb(eq, f, opts.sampleRate);
        ASSERT_FALSE(isNonFiniteBits(mag));
        EXPECT_LE(mag, 0.05f) << "Exceeded 0 dB at " << f << " Hz";
    }
}

TEST(AutoEQOptimizer, FormatPEQRoundTripsThroughParsePEQ)
{
    PEQPreset orig;
    orig.preampDb = -5.42f;
    orig.filters = {
        { FilterType::LOWSHELF,  95.5f,    4.25f, 0.71f },
        { FilterType::PEAK,      1250.0f, -3.10f, 2.40f },
        { FilterType::HIGHSHELF, 8200.0f,  2.80f, 0.85f },
        { FilterType::HIGHPASS,  22.0f,    0.0f,  0.707f },
        { FilterType::LOWPASS,   18500.0f, 0.0f,  0.707f },
    };

    const std::string text = formatPEQ(orig, "AutoEQ synthetic test");
    ASSERT_FALSE(text.empty());

    const auto tmpPath = std::filesystem::temp_directory_path() / "hearGOD_test_autoeq_rt.txt";
    {
        std::ofstream f(tmpPath);
        f << text;
    }

    auto parsed = parsePEQ(tmpPath.string(), 48000.0f);
    std::filesystem::remove(tmpPath);

    ASSERT_TRUE(parsed.has_value());
    EXPECT_NEAR(parsed->preampDb, orig.preampDb, 0.02f);
    ASSERT_EQ(parsed->filters.size(), orig.filters.size());
    for (size_t i = 0; i < orig.filters.size(); ++i) {
        EXPECT_EQ(parsed->filters[i].type, orig.filters[i].type);
        EXPECT_NEAR(parsed->filters[i].freqHz, orig.filters[i].freqHz, 0.2f);
        EXPECT_NEAR(parsed->filters[i].gainDb, orig.filters[i].gainDb, 0.02f);
        EXPECT_NEAR(parsed->filters[i].Q,      orig.filters[i].Q,      0.02f);
    }
}

TEST(AutoEQOptimizer, LoudnessMatchGainMatchesMidBoostWithin02Db)
{
    PEQPreset flat;
    flat.preampDb = 0.0f;

    // 1) Pure +4 dB mid-band boost via preamp
    PEQPreset flatPlus4;
    flatPlus4.preampDb = 4.0f;
    const float gain1 = computeLoudnessMatchGainDb(flat, flatPlus4, 48000.0f);
    EXPECT_NEAR(gain1, -4.0f, 0.2f);

    // 2) Broadband +4 dB mid-boost centered at 1 kHz (Q=0.4) — verify applying the computed
    // loudness match gain brings average 200-4000 Hz loudness to within 0.2 dB of ref.
    PEQPreset midBoost;
    midBoost.preampDb = 0.0f;
    midBoost.filters = {
        { FilterType::PEAK, 900.0f, 4.0f, 0.45f },
    };
    const float matchGain = computeLoudnessMatchGainDb(flat, midBoost, 48000.0f);
    EXPECT_LT(matchGain, -1.0f);
    EXPECT_GT(matchGain, -4.2f);

    PEQPreset matched = midBoost;
    matched.preampDb += matchGain;
    // Now residual loudness difference between flat and matched must be ~0 dB (< 0.2 dB)
    EXPECT_NEAR(computeLoudnessMatchGainDb(flat, matched, 48000.0f), 0.0f, 0.2f);

    // Symmetry check
    EXPECT_NEAR(computeLoudnessMatchGainDb(midBoost, flat, 48000.0f), -matchGain, 1e-3f);
}

TEST(AutoEQOptimizer, LoudnessMatchedBypassChainStaysFiniteAndWithinZeroDbfs)
{
    AudioConfig cfg;
    cfg.bufferFrames = BUFFER_FRAMES;
    cfg.masterGainDb = 0.0f;
    cfg.stereoEqMode = true;
    HearGodAudioProcessor proc(cfg);

    // Suppose A is an AutoEQ preset with -5 dB mid loudness; Bypass gets matched by -5 dB.
    auto bypassMatched = std::make_shared<BiquadChain>();
    bypassMatched->setPreamp(-5.0f);
    EXPECT_FALSE(bypassMatched->isEmpty());
    proc.setEQ(bypassMatched);

    std::array<float, BUFFER_FRAMES> inL{}, inR{}, outL{}, outR{};
    for (int f = 0; f < BUFFER_FRAMES; ++f) {
        const float s = 0.8f * std::sin(2.0f * 3.14159265f * 1000.0f * f / 48000.0f);
        inL[f] = inR[f] = s;
    }
    const float* inPtrs[2] = { inL.data(), inR.data() };
    float* outPtrs[2]      = { outL.data(), outR.data() };

    proc.audioDeviceIOCallbackWithContext(
        inPtrs, 2, outPtrs, 2, BUFFER_FRAMES, juce::AudioIODeviceCallbackContext{});

    float peak = 0.0f;
    for (int f = 0; f < BUFFER_FRAMES; ++f) {
        ASSERT_FALSE(isNonFiniteBits(outL[f]));
        ASSERT_FALSE(isNonFiniteBits(outR[f]));
        EXPECT_LE(std::abs(outL[f]), 1.0f);
        EXPECT_LE(std::abs(outR[f]), 1.0f);
        peak = std::max(peak, std::abs(outL[f]));
    }
    // -5 dB of 0.8 ≈ 0.45
    EXPECT_NEAR(peak, 0.8f * std::pow(10.0f, -5.0f / 20.0f), 0.05f);
}

TEST(AutoEQOptimizer, TamesHighTrebleCouplerNotchesWithoutExtremePreamp)
{
    // Simulate a realistic IEM raw FR relative to target:
    // mild +2 dB bass, -2 dB upper-bass hump at 200 Hz, and a sharp IEC711 coupler
    // resonance peak (+5 dB @ 8 kHz) followed by a deep cancellation notch (-14 dB @ 11 kHz).
    FRCurve rawFR;
    for (float f : makeLogGrid(20.0f, 20000.0f, 200)) {
        const float bass  = -2.0f / (1.0f + std::pow(f / 80.0f, 2.0f));
        const float hump  =  2.0f * std::exp(-0.5f * std::pow(std::log2(f / 200.0f) / 0.45f, 2.0f));
        const float peak8 =  5.0f * std::exp(-0.5f * std::pow(std::log2(f / 8000.0f) / 0.12f, 2.0f));
        const float dip11 = -14.0f * std::exp(-0.5f * std::pow(std::log2(f / 11000.0f) / 0.14f, 2.0f));
        rawFR.emplace_back(f, 75.0f + bass + hump + peak8 + dip11);
    }
    FRCurve target = makeFlatTarget(0.0f);

    AutoEQOptions opts;
    opts.maxFilters = 10;
    opts.sampleRate = 48000.0f;
    const PEQPreset eq = optimizePEQ(rawFR, target, opts);

    ASSERT_FALSE(eq.filters.empty());
    // Must not blow headroom chasing the 11 kHz coupler dip
    EXPECT_GE(eq.preampDb, -6.5f);
    for (const auto& f : eq.filters) {
        if (f.freqHz > 8000.0f) {
            EXPECT_LE(f.gainDb, 5.0f) << "Excessive high-treble boost at " << f.freqHz << " Hz";
            EXPECT_LE(f.Q, 3.0f) << "Overly sharp high-treble Q at " << f.freqHz << " Hz";
        }
    }
    // 20..5000 Hz tonal accuracy must still be tightly fitted
    const double lowMidRms = computeAlignedRmsErrorDb(rawFR, target, eq, opts.sampleRate, 20.0f, 5000.0f);
    EXPECT_LT(lowMidRms, 0.5);
}

TEST(AutoEQOptimizer, HighShelfDoesNotBypassHighTrebleCapAndBassHasNoMicroRipples)
{
    // Simulate a 711 IEM FR with a +8.8 dB 3 kHz ear-gain and -5.5 dB coupler rolloff at 10-13 kHz
    // matched against a Diamond-like target (+9 dB @ 3 kHz, +6 dB @ 10 kHz, +3 dB @ 12.5 kHz).
    FRCurve rawFR;
    FRCurve target;
    for (float f : makeLogGrid(20.0f, 20000.0f, 200)) {
        const float bass = 5.0f / (1.0f + std::pow(f / 110.0f, 2.0f));
        const float pinna = 8.8f * std::exp(-0.5f * std::pow(std::log2(f / 3000.0f) / 0.55f, 2.0f));
        const float dip711 = -11.5f * std::exp(-0.5f * std::pow(std::log2(f / 11000.0f) / 0.35f, 2.0f));
        rawFR.emplace_back(f, 75.0f + bass + pinna + dip711);

        const float tgtBass = 7.2f / (1.0f + std::pow(f / 100.0f, 2.0f));
        const float tgtPinna = 9.0f * std::exp(-0.5f * std::pow(std::log2(f / 3200.0f) / 0.65f, 2.0f));
        const float tgtAir = 5.5f * std::exp(-0.5f * std::pow(std::log2(f / 8500.0f) / 0.70f, 2.0f));
        target.emplace_back(f, tgtBass + tgtPinna + tgtAir);
    }

    AutoEQOptions opts;
    opts.maxFilters = 10;
    opts.sampleRate = 48000.0f;
    opts.measurementRig = "IEC60318-4";
    const PEQPreset eq = optimizePEQ(rawFR, target, opts);

    ASSERT_FALSE(eq.filters.empty());

    // Compute midband EQ gain (300..3000 Hz) so we measure relative net boost above 8 kHz
    double midSum = 0.0;
    int midCnt = 0;
    for (float f : makeLogGrid(300.0f, 3000.0f, 32)) {
        midSum += presetMagnitudeDb(eq, f, opts.sampleRate);
        ++midCnt;
    }
    const double midDb = midSum / midCnt;

    for (float f : makeLogGrid(10500.0f, 16000.0f, 32)) {
        const double netHighBoost = presetMagnitudeDb(eq, f, opts.sampleRate) - midDb;
        EXPECT_LE(netHighBoost, 5.6)
            << "Net high-treble boost bypassed cap at " << f << " Hz";
    }

    // No tiny high-Q sub-bass ripples (< 0.35 dB or Q > 2.8 below 200 Hz)
    for (const auto& flt : eq.filters) {
        EXPECT_GE(std::abs(flt.gainDb), 0.30f) << "Wasted micro-filter at " << flt.freqHz << " Hz";
        EXPECT_LE(flt.Q, 3.85f) << "Overly sharp ringing Q at " << flt.freqHz << " Hz";
        if (flt.freqHz < 200.0f && flt.type == FilterType::PEAK) {
            EXPECT_LE(flt.Q, 2.8f) << "Overly narrow bass Q at " << flt.freqHz << " Hz";
        }
    }
}

TEST(AutoEQOptimizer, PreservesPresenceAirBoostAroundNineToTenKhzWhenHeadphoneDips)
{
    // Planar-like curve (HE400se-style): -4.5 dB dip around 9.5-10 kHz vs +6 dB target.
    // PEQdB-style treble handling should keep 8-10 kHz airy (> +4.5 dB) instead of choking at +3 dB.
    FRCurve rawFR;
    FRCurve target;
    for (float f : makeLogGrid(20.0f, 20000.0f, 200)) {
        const float rawDip10k = -4.5f * std::exp(-0.5f * std::pow(std::log2(f / 10000.0f) / 0.45f, 2.0f));
        rawFR.emplace_back(f, rawDip10k);

        const float tgtAir = 6.0f * std::exp(-0.5f * std::pow(std::log2(f / 9000.0f) / 0.80f, 2.0f));
        target.emplace_back(f, tgtAir);
    }

    AutoEQOptions opts;
    opts.maxFilters = 10;
    opts.sampleRate = 48000.0f;
    const PEQPreset eq = optimizePEQ(rawFR, target, opts);
    ASSERT_FALSE(eq.filters.empty());

    double midSum = 0.0;
    for (float f : makeLogGrid(300.0f, 3000.0f, 32))
        midSum += presetMagnitudeDb(eq, f, opts.sampleRate);
    const double midDb = midSum / 32.0;

    const double boostAt9k5 = presetMagnitudeDb(eq, 9500.0f, opts.sampleRate) - midDb;
    EXPECT_GT(boostAt9k5, 4.5);
}

TEST(AutoEQOptimizer, ParseFRTextHandlesCommaSpaceHeadersLikeJM1Csv)
{
    const char* sample =
        "* Freq(Hz), SPL(dB)\n"
        "20.000000, 4.538\n"
        "1000.000000, 1.623\n"
        "3000.000000, 9.815\n"
        "16000.000000, -2.864\n";
    const auto pts = parseFRText(sample);
    ASSERT_EQ(pts.size(), 4u);
    EXPECT_NEAR(pts[0].first, 20.0f, 1e-3f);
    EXPECT_NEAR(pts[0].second, 4.538f, 1e-3f);
    EXPECT_NEAR(pts[2].first, 3000.0f, 1e-3f);
    EXPECT_NEAR(pts[2].second, 9.815f, 1e-3f);
    EXPECT_NEAR(pts[3].second, -2.864f, 1e-3f);
}
