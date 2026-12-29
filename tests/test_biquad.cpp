#include <gtest/gtest.h>
#include "hearGOD/biquad_chain.h"
#include "hearGOD/types.h"
#include <cmath>
#include <vector>

using namespace hearGOD;

// ---- helpers ---------------------------------------------------------------

// Generate one second of a pure sine, return peak amplitude after filtering
static float sinePeakAfterFilter(BiquadChain& chain, float freqHz, float sampleRate = 48000.0f)
{
    const int N = static_cast<int>(sampleRate);
    std::vector<float> buf(N * 2);  // stereo interleaved

    for (int i = 0; i < N; ++i) {
        float s = std::sin(2.0f * static_cast<float>(M_PI) * freqHz * i / sampleRate);
        buf[2 * i]     = s;
        buf[2 * i + 1] = s;
    }

    // steady state: process in BUFFER_FRAMES blocks
    float peak = 0.0f;
    int offset = 0;
    while (offset + BUFFER_FRAMES <= N) {
        chain.processStereoInterleaved(buf.data() + 2 * offset, BUFFER_FRAMES);
        // measure only last 0.5s (skip transient)
        if (offset > N / 2) {
            for (int i = 0; i < BUFFER_FRAMES; ++i)
                peak = std::max(peak, std::abs(buf[2 * (offset + i)]));
        }
        offset += BUFFER_FRAMES;
    }
    return peak;
}

// ---------------------------------------------------------------------------

TEST(BiquadChain, IsEmptyWithNoFilters)
{
    BiquadChain chain;
    EXPECT_TRUE(chain.isEmpty());
}

TEST(BiquadChain, NotEmptyAfterSetFilters)
{
    BiquadChain chain;
    BiquadCoeff c = makeBiquad(FilterType::PEAK, 1000.0f, 0.0f, 1.0f, 48000.0f);
    chain.setFilters({c});
    EXPECT_FALSE(chain.isEmpty());
}

TEST(BiquadChain, PassthroughAtUnityGain)
{
    // Peak @ 1kHz with 0 dB gain → unity
    BiquadChain chain;
    BiquadCoeff c = makeBiquad(FilterType::PEAK, 1000.0f, 0.0f, 1.0f, 48000.0f);
    chain.setFilters({c});

    float peak = sinePeakAfterFilter(chain, 1000.0f);
    EXPECT_NEAR(peak, 1.0f, 0.01f);
}

TEST(BiquadChain, LowpassAttenuatesAboveCutoff)
{
    // LPF @ 200 Hz — a 4kHz tone should be well below -20 dB (amplitude < 0.1)
    BiquadChain chain;
    BiquadCoeff c = makeBiquad(FilterType::LOWPASS, 200.0f, 0.0f, 0.707f, 48000.0f);
    chain.setFilters({c});

    float peak = sinePeakAfterFilter(chain, 4000.0f);
    EXPECT_LT(peak, 0.1f);
}

TEST(BiquadChain, LowpassPassesBelowCutoff)
{
    // LPF @ 4000 Hz — a 100 Hz tone should pass (amplitude > 0.9)
    BiquadChain chain;
    BiquadCoeff c = makeBiquad(FilterType::LOWPASS, 4000.0f, 0.0f, 0.707f, 48000.0f);
    chain.setFilters({c});

    float peak = sinePeakAfterFilter(chain, 100.0f);
    EXPECT_GT(peak, 0.9f);
}

TEST(BiquadChain, HighpassAttenuatesBelowCutoff)
{
    BiquadChain chain;
    BiquadCoeff c = makeBiquad(FilterType::HIGHPASS, 4000.0f, 0.0f, 0.707f, 48000.0f);
    chain.setFilters({c});

    float peak = sinePeakAfterFilter(chain, 100.0f);
    EXPECT_LT(peak, 0.1f);
}

TEST(BiquadChain, PeakBoostIncreasesAmplitude)
{
    // +6 dB peak @ 1 kHz → amplitude ≈ 2.0 at that frequency
    BiquadChain chain;
    BiquadCoeff c = makeBiquad(FilterType::PEAK, 1000.0f, 6.0f, 1.0f, 48000.0f);
    chain.setFilters({c});

    float peak = sinePeakAfterFilter(chain, 1000.0f);
    EXPECT_NEAR(peak, 2.0f, 0.1f);
}

TEST(BiquadChain, PeakCutReducesAmplitude)
{
    // -6 dB peak @ 1 kHz → amplitude ≈ 0.5
    BiquadChain chain;
    BiquadCoeff c = makeBiquad(FilterType::PEAK, 1000.0f, -6.0f, 1.0f, 48000.0f);
    chain.setFilters({c});

    float peak = sinePeakAfterFilter(chain, 1000.0f);
    EXPECT_NEAR(peak, 0.5f, 0.05f);
}

TEST(BiquadChain, MultipleSectionsStack)
{
    // Two +6 dB peaks @ same freq → ≈ +12 dB (amplitude ≈ 4.0)
    BiquadChain chain;
    BiquadCoeff c = makeBiquad(FilterType::PEAK, 1000.0f, 6.0f, 1.0f, 48000.0f);
    chain.setFilters({c, c});

    float peak = sinePeakAfterFilter(chain, 1000.0f);
    EXPECT_NEAR(peak, 4.0f, 0.2f);
}

TEST(BiquadChain, LfeButterworth120HzAttenuation)
{
    // Validate the LFE biquad math used in NUOLSEngine inline:
    // Butterworth LPF 120 Hz / 48kHz — 1 kHz should be deeply attenuated
    // Build it via makeBiquad LOWPASS as a proxy check
    BiquadChain chain;
    BiquadCoeff s1 = makeBiquad(FilterType::LOWPASS, 120.0f, 0.0f, 0.54120f, 48000.0f);
    BiquadCoeff s2 = makeBiquad(FilterType::LOWPASS, 120.0f, 0.0f, 1.30656f, 48000.0f);
    chain.setFilters({s1, s2});

    float peak = sinePeakAfterFilter(chain, 1000.0f);
    EXPECT_LT(peak, 0.01f);  // > 40 dB attenuation at 1 kHz

    // 40 Hz should pass
    BiquadChain chain2;
    chain2.setFilters({s1, s2});
    float peakLow = sinePeakAfterFilter(chain2, 40.0f);
    EXPECT_GT(peakLow, 0.9f);
}

// Compute exact steady-state magnitude in dB of a biquad at freqHz
static double coeffMagnitudeDb(const BiquadCoeff& c, double freqHz, double sampleRate)
{
    const double w = 2.0 * M_PI * freqHz / sampleRate;
    const double cw = std::cos(w), c2w = std::cos(2.0 * w);
    const double sw = std::sin(w), s2w = std::sin(2.0 * w);
    const double nR = c.b0 + c.b1 * cw + c.b2 * c2w;
    const double nI = -(c.b1 * sw + c.b2 * s2w);
    const double dR = 1.0 + c.a1 * cw + c.a2 * c2w;
    const double dI = -(c.a1 * sw + c.a2 * s2w);
    const double mag2 = (nR * nR + nI * nI) / (dR * dR + dI * dI);
    return 10.0 * std::log10(mag2);
}

// AutoEQ / Equalizer APO shelf reference using alpha = sin(w0) / (2 * Q)
static double autoEqShelfRefDb(bool highShelf, double fc, double gainDb,
                               double Q, double evalFreq, double sr)
{
    const double A = std::pow(10.0, gainDb / 40.0);
    const double sqA = std::sqrt(A);
    const double w0 = 2.0 * M_PI * fc / sr;
    const double cw = std::cos(w0);
    const double sw = std::sin(w0);
    const double alpha = sw / (2.0 * Q);

    BiquadCoeff ref{};
    if (!highShelf) {
        const double a0inv = 1.0 / ((A + 1.0) + (A - 1.0) * cw + 2.0 * sqA * alpha);
        ref.b0 = static_cast<float>(A * ((A + 1.0) - (A - 1.0) * cw + 2.0 * sqA * alpha) * a0inv);
        ref.b1 = static_cast<float>(2.0 * A * ((A - 1.0) - (A + 1.0) * cw) * a0inv);
        ref.b2 = static_cast<float>(A * ((A + 1.0) - (A - 1.0) * cw - 2.0 * sqA * alpha) * a0inv);
        ref.a1 = static_cast<float>(-2.0 * ((A - 1.0) + (A + 1.0) * cw) * a0inv);
        ref.a2 = static_cast<float>(((A + 1.0) + (A - 1.0) * cw - 2.0 * sqA * alpha) * a0inv);
    } else {
        const double a0inv = 1.0 / ((A + 1.0) - (A - 1.0) * cw + 2.0 * sqA * alpha);
        ref.b0 = static_cast<float>(A * ((A + 1.0) + (A - 1.0) * cw + 2.0 * sqA * alpha) * a0inv);
        ref.b1 = static_cast<float>(-2.0 * A * ((A - 1.0) + (A + 1.0) * cw) * a0inv);
        ref.b2 = static_cast<float>(A * ((A + 1.0) + (A - 1.0) * cw - 2.0 * sqA * alpha) * a0inv);
        ref.a1 = static_cast<float>(2.0 * ((A - 1.0) - (A + 1.0) * cw) * a0inv);
        ref.a2 = static_cast<float>(((A + 1.0) - (A - 1.0) * cw - 2.0 * sqA * alpha) * a0inv);
    }
    return coeffMagnitudeDb(ref, evalFreq, sr);
}

TEST(BiquadChain, LowShelfMatchesAutoEqQFormula)
{
    constexpr float sr = 48000.0f;

    // Q = 0.707 and Q = 1.4 both differ significantly between slope-S and Q=sin(w0)/(2*alpha)
    for (float Q : {0.707f, 1.4f}) {
        BiquadCoeff c = makeBiquad(FilterType::LOWSHELF, 105.0f, 6.0f, Q, sr);
        for (double f : {20.0, 60.0, 105.0, 200.0, 1000.0}) {
            double got = coeffMagnitudeDb(c, f, sr);
            double exp = autoEqShelfRefDb(false, 105.0, 6.0, Q, f, sr);
            EXPECT_NEAR(got, exp, 0.01) << "LOWSHELF Q=" << Q << " at " << f << " Hz";
        }
    }

    // Also verify actual processed sine amplitude at 20 Hz for Q = 1.4
    BiquadChain chain;
    BiquadCoeff c = makeBiquad(FilterType::LOWSHELF, 40.0f, 6.0f, 1.4f, sr);
    chain.setFilters({c});
    float peakDb = 20.0f * std::log10(sinePeakAfterFilter(chain, 20.0f, sr));
    double expDb = autoEqShelfRefDb(false, 40.0, 6.0, 1.4, 20.0, sr);
    EXPECT_NEAR(peakDb, expDb, 0.15);
}

TEST(BiquadChain, HighShelfMatchesAutoEqQFormula)
{
    constexpr float sr = 48000.0f;

    for (float Q : {0.707f, 1.4f}) {
        BiquadCoeff c = makeBiquad(FilterType::HIGHSHELF, 8000.0f, 6.0f, Q, sr);
        for (double f : {1000.0, 6000.0, 8000.0, 12700.0, 18000.0}) {
            double got = coeffMagnitudeDb(c, f, sr);
            double exp = autoEqShelfRefDb(true, 8000.0, 6.0, Q, f, sr);
            EXPECT_NEAR(got, exp, 0.01) << "HIGHSHELF Q=" << Q << " at " << f << " Hz";
        }
    }

    // Verify processed sine amplitude at 12.7 kHz for Q = 1.4
    BiquadChain chain;
    BiquadCoeff c = makeBiquad(FilterType::HIGHSHELF, 10000.0f, 6.0f, 1.4f, sr);
    chain.setFilters({c});
    float peakDb = 20.0f * std::log10(sinePeakAfterFilter(chain, 12700.0f, sr));
    double expDb = autoEqShelfRefDb(true, 10000.0, 6.0, 1.4, 12700.0, sr);
    EXPECT_NEAR(peakDb, expDb, 0.15);
}
