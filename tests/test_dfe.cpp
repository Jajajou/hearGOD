#include <gtest/gtest.h>
#include "hearGOD/dfe_compensator.h"
#include "hearGOD/output_limiter.h"
#include <Accelerate/Accelerate.h>
#include <algorithm>
#include <cmath>
#include <numbers>
#include <vector>

using namespace hearGOD;

namespace {

std::vector<float> makeImpulseWithFilter(int len, int sr, auto&& magShapeFn)
{
    int n = 1;
    while (n < len * 2 || n < 1024) n <<= 1;

    std::vector<float> re(n, 0.0f), im(n, 0.0f);
    for (int k = 0; k <= n / 2; ++k) {
        const float freq = static_cast<float>(k) * sr / static_cast<float>(n);
        const float db = magShapeFn(freq);
        const float mag = std::pow(10.0f, db / 20.0f);
        re[k] = mag;
        if (k > 0 && k < n / 2) re[n - k] = mag;
    }

    auto inv = vDSP_DFT_zop_CreateSetup(nullptr, n, vDSP_DFT_INVERSE);
    vDSP_DFT_Execute(inv, re.data(), im.data(), re.data(), im.data());
    vDSP_DFT_DestroySetup(inv);

    // Circular shift into causal IR starting at sample 16
    std::vector<float> ir(len, 0.0f);
    const int offset = 16;
    const float scale = 1.0f / static_cast<float>(n);
    for (int i = 0; i < len; ++i) {
        const int srcIdx = (i - offset + n) % n;
        ir[i] = re[srcIdx] * scale;
    }
    return ir;
}

float spectrumDbAt(const std::vector<float>& ir, float targetFreq, int sr)
{
    int n = 1;
    while (n < static_cast<int>(ir.size()) * 2 || n < 2048) n <<= 1;
    auto fwd = vDSP_DFT_zop_CreateSetup(nullptr, n, vDSP_DFT_FORWARD);
    std::vector<float> re(n, 0.0f), im(n, 0.0f);
    std::copy(ir.begin(), ir.end(), re.begin());
    vDSP_DFT_Execute(fwd, re.data(), im.data(), re.data(), im.data());
    vDSP_DFT_DestroySetup(fwd);

    const int b0 = std::max(1, static_cast<int>(std::round(targetFreq * n / sr * 0.90)));
    const int b1 = std::min(n / 2 - 1, static_cast<int>(std::round(targetFreq * n / sr * 1.10)));
    double powSum = 0.0;
    int cnt = 0;
    for (int b = b0; b <= b1; ++b) {
        powSum += static_cast<double>(re[b]) * re[b] + static_cast<double>(im[b]) * im[b];
        ++cnt;
    }
    return static_cast<float>(10.0 * std::log10(std::max(powSum / std::max(cnt, 1), 1e-18)));
}

} // namespace

TEST(DFECompensator, DefaultDfePolicyMatchesKnownDatasets)
{
    EXPECT_FALSE(defaultDfeEnabledForSofa("/tmp/D1_48K_24bit_256tap_FIR_SOFA.sofa"));
    EXPECT_FALSE(defaultDfeEnabledForSofa("hrtf/sadie2/D1_BRIR_SOFA/D1_48K_24bit_0.3s_SimpleFreeFieldHRIR.sofa"));
    EXPECT_FALSE(defaultDfeEnabledForSofa("hrtf/ari/dtf_nh1230.sofa"));
    EXPECT_TRUE(defaultDfeEnabledForSofa("data/hrir/FABIAN_HRIR_measured_HATO_0.sofa"));
    EXPECT_TRUE(defaultDfeEnabledForSofa("hrtf/3d3a/Subject1_HRIR.sofa"));
}

TEST(DFECompensator, RegularizesWarmRoomBRIRWithoutExplodingHighTreble)
{
    // Even when DFE is explicitly enabled on a warm-room BRIR (-5 dB @ 16 kHz),
    // high-frequency regularization caps boost above 7.5 kHz to <= +2.5 dB.
    const int sr = 48000;
    const int len = 512;
    auto ir1 = makeImpulseWithFilter(len, sr, [](float f) {
        if (f < 20.0f) return 0.0f;
        const float roomMid = -2.0f * std::exp(-0.5f * std::pow(std::log2(f / 3500.0f) / 0.8f, 2.0f));
        const float hfTilt = (f > 6000.0f) ? -5.0f * std::log2(f / 6000.0f) / std::log2(16000.0f / 6000.0f) : 0.0f;
        return roomMid + hfTilt;
    });
    std::vector<std::vector<float>> all(12, ir1);

    DFECompensator dfe;
    dfe.compute(all, len, 0, sr);
    ASSERT_TRUE(dfe.isReady());
    auto out = dfe.apply(ir1.data(), len);

    const float in16k  = spectrumDbAt(ir1, 16000.0f, sr) - spectrumDbAt(ir1, 1000.0f, sr);
    const float out16k = spectrumDbAt(out, 16000.0f, sr) - spectrumDbAt(out, 1000.0f, sr);
    // Regularized inverse cannot invert a -5 dB HF rolloff into a +5 dB spike;
    // net gain added at 16 kHz stays <= +2.5 dB.
    EXPECT_LE(out16k - in16k, 2.5f);
    EXPECT_LE(out16k, 0.0f);
}

TEST(DFECompensator, FlattensPinnaHumpWithoutExplodingHighTrebleNotch)
{
    // Simulate an unequalized head (FABIAN-like):
    // +10 dB ear-canal/pinna peak at 4 kHz, plus a deep -12 dB directional notch at 13 kHz
    // in half the measurements so raw 1/mean(|H|) would over-boost 12-16 kHz.
    const int sr = 48000;
    const int len = 256;
    auto makeHeadIR = [&](float notchDepthDb) {
        return makeImpulseWithFilter(len, sr, [&](float f) {
            if (f < 20.0f) return 0.0f;
            const float pinna = 10.5f * std::exp(-0.5f * std::pow(std::log2(f / 4000.0f) / 0.55f, 2.0f));
            const float hfNotch = notchDepthDb * std::exp(-0.5f * std::pow(std::log2(f / 13000.0f) / 0.25f, 2.0f));
            return pinna + hfNotch;
        });
    };

    std::vector<std::vector<float>> all;
    for (int i = 0; i < 6; ++i) all.push_back(makeHeadIR(0.0f));
    for (int i = 0; i < 6; ++i) all.push_back(makeHeadIR(-16.0f));

    // Probe a front-like IR (with pinna peak and NO 13 kHz notch)
    const auto frontRaw = all[0];

    DFECompensator dfe;
    dfe.compute(all, len, 0, sr);
    ASSERT_TRUE(dfe.isReady());

    const auto frontComp = dfe.apply(frontRaw.data(), len);
    for (float s : frontComp) {
        ASSERT_FALSE(isNonFiniteBits(s));
    }

    const float comp4k  = spectrumDbAt(frontComp, 4000.0f, sr)  - spectrumDbAt(frontComp, 1000.0f, sr);
    const float comp13k = spectrumDbAt(frontComp, 13000.0f, sr) - spectrumDbAt(frontComp, 1000.0f, sr);
    const float comp16k = spectrumDbAt(frontComp, 16000.0f, sr) - spectrumDbAt(frontComp, 1000.0f, sr);

    // Pinna peak at 4 kHz should be reduced from +10.5 dB down to within +-3 dB
    EXPECT_LT(comp4k, 3.0f);
    EXPECT_GT(comp4k, -3.0f);

    // Regularization must prevent a +6..+12 dB spike at 13-16 kHz
    EXPECT_LE(comp13k, 3.5f);
    EXPECT_LE(comp16k, 3.5f);
}
