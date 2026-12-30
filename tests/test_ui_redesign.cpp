#include <gtest/gtest.h>
#include "hearGOD/eq_graph_lut.h"
#include "hearGOD/speaker_radar.h"
#include "hearGOD/types.h"
#include <cmath>
#include <vector>

using namespace hearGOD;

TEST(UiRedesignMath, BandMeanNormalizes300HzTo3kHzLogAverage)
{
    std::vector<std::pair<float, float>> flatOffset = {
        { 20.0f, 82.0f },
        { 300.0f, 84.0f },
        { 1000.0f, 86.0f },
        { 3000.0f, 84.0f },
        { 20000.0f, 80.0f }
    };

    const float mean = computeBandMeanDb(flatOffset, 300.0f, 3000.0f);
    EXPECT_NEAR(mean, 85.0f, 0.25f);
}

TEST(UiRedesignMath, BandMeanHandlesEmptyAndSinglePoint)
{
    EXPECT_FLOAT_EQ(computeBandMeanDb({}, 300.0f, 3000.0f), 0.0f);
    std::vector<std::pair<float, float>> one = { { 1000.0f, 77.5f } };
    EXPECT_FLOAT_EQ(computeBandMeanDb(one, 300.0f, 3000.0f), 77.5f);
}

TEST(UiRedesignMath, FractionalSpectrumBinInterpolatesSmoothlyBelow200Hz)
{
    // 8192-point FFT at 48 kHz -> 4096 bins, 5.859375 Hz/bin.
    constexpr int kSpecBins = 4096;
    std::vector<float> specDb(kSpecBins, -90.0f);
    // Ramp between bin 5 (~29 Hz) and bin 20 (~117 Hz)
    for (int b = 1; b < 40; ++b)
        specDb[b] = -60.0f + static_cast<float>(b);

    auto freqLut = buildFreqLut(400);
    auto fracLut = buildSpecFracBinLut(freqLut, 48000.0f, kSpecBins);
    ASSERT_EQ(fracLut.size(), freqLut.size());

    // Sample consecutive pixels around 50..120 Hz: must vary smoothly, not jump in huge steps.
    float prev = sampleSpectrumDb(specDb.data(), kSpecBins, fracLut[20], -90.0f);
    for (size_t x = 21; x < 100; ++x) {
        const float cur = sampleSpectrumDb(specDb.data(), kSpecBins, fracLut[x], -90.0f);
        EXPECT_GE(cur, prev - 1e-4f);
        EXPECT_LE(cur - prev, 1.5f);
        prev = cur;
    }
}

TEST(UiRedesignMath, SpeakerRadarProjectsFrontLeftRightBackAndHeightCorrectly)
{
    constexpr float kCx = 100.0f, kCy = 100.0f, kEarR = 80.0f, kTopR = 50.0f;

    const auto fc = projectSpeakerToRadar(speakerInfo(Channel::FC), kCx, kCy, kEarR, kTopR);
    EXPECT_NEAR(fc.x, kCx, 0.01f);
    EXPECT_NEAR(fc.y, kCy - kEarR, 0.01f);
    EXPECT_FALSE(fc.isHeight);

    const auto sl = projectSpeakerToRadar(speakerInfo(Channel::SL), kCx, kCy, kEarR, kTopR);
    EXPECT_NEAR(sl.x, kCx - kEarR, 0.01f);
    EXPECT_NEAR(sl.y, kCy, 0.01f);

    const auto sr = projectSpeakerToRadar(speakerInfo(Channel::SR), kCx, kCy, kEarR, kTopR);
    EXPECT_NEAR(sr.x, kCx + kEarR, 0.01f);
    EXPECT_NEAR(sr.y, kCy, 0.01f);

    const auto tfl = projectSpeakerToRadar(speakerInfo(Channel::TFL), kCx, kCy, kEarR, kTopR);
    EXPECT_TRUE(tfl.isHeight);
    EXPECT_LT(tfl.x, kCx);
    EXPECT_LT(tfl.y, kCy);
    const float distTfl = std::hypot(tfl.x - kCx, tfl.y - kCy);
    EXPECT_NEAR(distTfl, kTopR, 0.5f);

    const auto lfe = projectSpeakerToRadar(speakerInfo(Channel::LFE), kCx, kCy, kEarR, kTopR);
    EXPECT_TRUE(lfe.isLFE);
}

TEST(UiRedesignMath, AlignedResultCurveRemovesPreampShiftToMatchTarget)
{
    const auto freqLut = buildFreqLut(256);
    std::vector<std::pair<float, float>> rawNorm;
    for (float f : freqLut)
        rawNorm.emplace_back(f, (f < 200.0f) ? 3.0f : 0.0f);

    // EQ with -12 dB preamp + -3 dB bass cut (matches rawNorm in bass, shifted by preamp)
    std::vector<float> eqMag(freqLut.size(), -12.0f);
    for (size_t i = 0; i < freqLut.size(); ++i) {
        if (freqLut[i] < 200.0f)
            eqMag[i] -= 3.0f;
    }

    const auto bandAligned = buildAlignedResultCurve(rawNorm, freqLut, eqMag, true, 1000.0f);
    ASSERT_EQ(bandAligned.size(), freqLut.size());
    EXPECT_NEAR(computeBandMeanDb(bandAligned, 300.0f, 3000.0f), 0.0f, 0.05f);
    EXPECT_NEAR(bandAligned.front().second, 0.0f, 0.05f);

    const auto freqAligned = buildAlignedResultCurve(rawNorm, freqLut, eqMag, false, 1000.0f);
    EXPECT_NEAR(interpolateLogFreq(freqAligned, 1000.0f), 0.0f, 0.05f);
}
