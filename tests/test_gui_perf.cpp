#include <gtest/gtest.h>
#include "hearGOD/eq_graph_lut.h"
#include "hearGOD/meter_math.h"
#include <cmath>
#include <vector>

using namespace hearGOD;

TEST(EQGraphLut, EmptyAndSinglePixelWidths)
{
    EXPECT_TRUE(buildFreqLut(0).empty());
    EXPECT_TRUE(buildFreqLut(-5).empty());

    const auto one = buildFreqLut(1);
    ASSERT_EQ(one.size(), 1u);
    EXPECT_FLOAT_EQ(one[0], 20.0f);
}

TEST(EQGraphLut, LogSpacedEndpointsAndMonotonicity)
{
    constexpr int W = 513;
    const auto lut = buildFreqLut(W);
    ASSERT_EQ(static_cast<int>(lut.size()), W);
    EXPECT_NEAR(lut.front(), 20.0f, 1e-4f);
    EXPECT_NEAR(lut.back(), 20000.0f, 1e-2f);
    // Exact log midpoint between 20 Hz and 20 kHz is sqrt(20 * 20000) = 632.4555 Hz
    EXPECT_NEAR(lut[256], std::sqrt(20.0f * 20000.0f), 0.5f);

    for (int x = 1; x < W; ++x)
        EXPECT_GT(lut[x], lut[x - 1]);
}

TEST(EQGraphLut, SpecBinLutRespectsNyquistAndFallback)
{
    const auto freqLut = buildFreqLut(512);

    // At 48 kHz, Nyquist = 24 kHz > 20 kHz, so all bins are valid in [1, 1023]
    const auto bins48k = buildSpecBinLut(freqLut, 48000.0f, 1024);
    ASSERT_EQ(bins48k.size(), freqLut.size());
    for (size_t i = 0; i < bins48k.size(); ++i) {
        EXPECT_GE(bins48k[i], 1);
        EXPECT_LE(bins48k[i], 1023);
        if (i > 0)
            EXPECT_GE(bins48k[i], bins48k[i - 1]);
    }

    // At 32 kHz, Nyquist = 16 kHz, so pixels above 16 kHz must map to -1
    const auto bins32k = buildSpecBinLut(freqLut, 32000.0f, 1024);
    bool sawCutoff = false;
    for (size_t i = 0; i < bins32k.size(); ++i) {
        if (freqLut[i] > 16000.0f) {
            EXPECT_EQ(bins32k[i], -1);
            sawCutoff = true;
        } else {
            EXPECT_GE(bins32k[i], 1);
        }
    }
    EXPECT_TRUE(sawCutoff);

    // Non-positive sampleRate falls back to 48 kHz
    EXPECT_EQ(buildSpecBinLut(freqLut, 0.0f, 1024), bins48k);
}

TEST(EQGraphLut, InterpolatesInLogFrequencySpace)
{
    const std::vector<std::pair<float, float>> pts = {
        {100.0f, 0.0f},
        {10000.0f, 10.0f}
    };

    EXPECT_FLOAT_EQ(interpolateLogFreq({}, 1000.0f), 0.0f);
    EXPECT_FLOAT_EQ(interpolateLogFreq(pts, 20.0f), 0.0f);
    EXPECT_FLOAT_EQ(interpolateLogFreq(pts, 20000.0f), 10.0f);
    EXPECT_NEAR(interpolateLogFreq(pts, 1000.0f), 5.0f, 1e-4f);
}

TEST(EQGraphLut, SpectrumVisibleEnergyIgnoresDCAndDetectsSignal)
{
    std::vector<float> bins(1024, -120.0f);
    bins[0] = 0.0f; // DC bin must be ignored
    EXPECT_FALSE(spectrumHasVisibleEnergy(bins.data(), static_cast<int>(bins.size()), -90.0f));

    bins[100] = -89.5f;
    EXPECT_TRUE(spectrumHasVisibleEnergy(bins.data(), static_cast<int>(bins.size()), -90.0f));
}

TEST(MeterMath, SilentIdleDoesNotTriggerRepaint)
{
    MeterChannelState ch;
    EXPECT_FALSE(updateMeterChannel(ch, 0.0f));
    EXPECT_FALSE(updateMeterChannel(ch, 5e-5f)); // below -80 dBFS floor
    EXPECT_FLOAT_EQ(ch.display, 0.0f);
    EXPECT_FLOAT_EQ(ch.hold, 0.0f);
}

TEST(MeterMath, DecayAndHoldAt30HzMatches50HzBallistics)
{
    MeterChannelState ch;
    EXPECT_TRUE(updateMeterChannel(ch, 0.5f));
    EXPECT_FLOAT_EQ(ch.display, 0.5f);
    EXPECT_FLOAT_EQ(ch.hold, 0.5f);
    EXPECT_EQ(ch.holdCount, kMeterHoldFrames30Hz);

    // During the 24-frame hold period, hold stays pinned at 0.5f while display decays
    for (int f = 0; f < kMeterHoldFrames30Hz; ++f) {
        EXPECT_TRUE(updateMeterChannel(ch, 0.0f));
        EXPECT_FLOAT_EQ(ch.hold, 0.5f);
    }

    // Frame 25 starts decaying the hold marker
    EXPECT_TRUE(updateMeterChannel(ch, 0.0f));
    EXPECT_NEAR(ch.hold, 0.5f * kMeterDecay30Hz, 1e-6f);

    // Run remaining frames to reach 30 total decay frames (1 second at 30 Hz)
    for (int f = kMeterHoldFrames30Hz + 1; f < 30; ++f)
        updateMeterChannel(ch, 0.0f);

    const float expected50Hz1Sec = 0.5f * std::pow(0.90f, 50.0f);
    EXPECT_NEAR(ch.display, expected50Hz1Sec, 1e-4f);

    // Decay all the way to silence -> eventually snaps to 0 and stops dirtying
    bool snappedToZero = false;
    for (int f = 0; f < 200; ++f) {
        const bool changed = updateMeterChannel(ch, 0.0f);
        if (!changed && ch.display == 0.0f && ch.hold == 0.0f) {
            snappedToZero = true;
            break;
        }
    }
    EXPECT_TRUE(snappedToZero);
    EXPECT_FALSE(updateMeterChannel(ch, 0.0f));
}
