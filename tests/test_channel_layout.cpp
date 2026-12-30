#include <gtest/gtest.h>
#include "hearGOD/types.h"
#include "hearGOD/channel_layout.h"
#include "hearGOD/channel_router.h"
#include "hearGOD/nuols_engine.h"

#include <array>
#include <cmath>
#include <set>
#include <string>
#include <vector>

using namespace hearGOD;

namespace {

std::vector<float> impulseAt(int length, int sampleIdx, float amp = 1.0f)
{
    std::vector<float> buf(length, 0.0f);
    if (sampleIdx >= 0 && sampleIdx < length)
        buf[sampleIdx] = amp;
    return buf;
}

void splitLR(const float* interleaved, int frames,
             std::vector<float>& L, std::vector<float>& R)
{
    L.resize(frames);
    R.resize(frames);
    for (int i = 0; i < frames; ++i) {
        L[i] = interleaved[2 * i];
        R[i] = interleaved[2 * i + 1];
    }
}

float maxAbs(const std::vector<float>& v)
{
    float m = 0.0f;
    for (float x : v) m = std::max(m, std::abs(x));
    return m;
}

} // namespace

// ---------------------------------------------------------------------------
// 1. Single speaker table consistency
// ---------------------------------------------------------------------------

TEST(SpeakerTable, All16ChannelsPresentAndIndexedConsistently)
{
    ASSERT_EQ(SPEAKER_TABLE.size(), static_cast<size_t>(MAX_CHANNELS));

    std::set<std::string> tags;
    std::set<std::string> names;
    int lfeCount = 0;

    for (int i = 0; i < MAX_CHANNELS; ++i) {
        const auto& info = SPEAKER_TABLE[i];
        EXPECT_EQ(static_cast<int>(info.channel), i) << "Index mismatch at " << i;
        EXPECT_NE(info.tag, nullptr);
        EXPECT_NE(info.name, nullptr);
        EXPECT_GT(std::string(info.tag).size(), 0u);
        EXPECT_GT(std::string(info.name).size(), 0u);
        EXPECT_TRUE(tags.insert(info.tag).second) << "Duplicate tag: " << info.tag;
        EXPECT_TRUE(names.insert(info.name).second) << "Duplicate name: " << info.name;
        EXPECT_NEAR(info.position.distance, 1.0f, 1e-6f);
        if (info.isLFE) ++lfeCount;

        // Accessor & backwards-compat arrays must match the single table
        const auto& byAccessor = speakerInfo(info.channel);
        EXPECT_EQ(byAccessor.channel, info.channel);
        EXPECT_STREQ(byAccessor.tag, info.tag);
        EXPECT_STREQ(byAccessor.name, info.name);
        EXPECT_STREQ(channelName(info.channel), info.tag);
        EXPECT_FLOAT_EQ(SPEAKER_POSITIONS_7_1_4[i].azimuth, info.position.azimuth);
        EXPECT_FLOAT_EQ(SPEAKER_POSITIONS_7_1_4[i].elevation, info.position.elevation);
        EXPECT_FLOAT_EQ(SPEAKER_POSITIONS_7_1_4[i].distance, info.position.distance);
    }

    EXPECT_EQ(lfeCount, 1);
    EXPECT_TRUE(speakerInfo(Channel::LFE).isLFE);
    EXPECT_STREQ(channelName(Channel::INVALID), "INVALID");
}

TEST(SpeakerTable, Atmos916CanonicalAngles)
{
    struct ExpectedAngle {
        Channel ch;
        float az;
        float el;
        bool isLFE;
    };
    const ExpectedAngle expected[] = {
        { Channel::FL,   30.0f,  0.0f, false },
        { Channel::FR,  -30.0f,  0.0f, false },
        { Channel::FC,    0.0f,  0.0f, false },
        { Channel::LFE,   0.0f,  0.0f, true  },
        { Channel::SL,   90.0f,  0.0f, false },
        { Channel::SR,  -90.0f,  0.0f, false },
        { Channel::BL,  135.0f,  0.0f, false },
        { Channel::BR, -135.0f,  0.0f, false },
        { Channel::LW,   60.0f,  0.0f, false },
        { Channel::RW,  -60.0f,  0.0f, false },
        { Channel::TFL,  45.0f, 45.0f, false },
        { Channel::TFR, -45.0f, 45.0f, false },
        { Channel::TSL,  90.0f, 45.0f, false },
        { Channel::TSR, -90.0f, 45.0f, false },
        { Channel::TBL, 135.0f, 45.0f, false },
        { Channel::TBR,-135.0f, 45.0f, false },
    };

    for (const auto& e : expected) {
        const auto& info = speakerInfo(e.ch);
        EXPECT_NEAR(info.position.azimuth, e.az, 1e-4f) << info.tag;
        EXPECT_NEAR(info.position.elevation, e.el, 1e-4f) << info.tag;
        EXPECT_EQ(info.isLFE, e.isLFE) << info.tag;
    }
}

// ---------------------------------------------------------------------------
// 2. CoreAudio label mapping & Atmos 9.1.6 fallback
// ---------------------------------------------------------------------------

TEST(ChannelLayout, MapsAll16CoreAudioAtmos916Labels)
{
    // Exact macOS BlackHole 16ch kAudioDevicePropertyPreferredChannelLayout labels:
    // kAudioChannelLayoutTag_Atmos_9_1_6
    const std::array<uint32_t, 16> labels = {
        1, 2, 3, 4, 5, 6, 33, 34, 35, 36, 13, 15, 49, 51, 52, 54
    };
    const ChannelMap expected = {
        Channel::FL,  Channel::FR,  Channel::FC,  Channel::LFE,
        Channel::SL,  Channel::SR,  Channel::BL,  Channel::BR,
        Channel::LW,  Channel::RW,  Channel::TFL, Channel::TFR,
        Channel::TSL, Channel::TSR, Channel::TBL, Channel::TBR,
    };

    for (int i = 0; i < 16; ++i) {
        EXPECT_EQ(channelFromCoreAudioLabel(labels[i]), expected[i])
            << "Label " << labels[i] << " at slot " << i;
    }

    auto info = mapCoreAudioLabels(labels.data(), static_cast<int>(labels.size()));
    EXPECT_TRUE(info.fromDevice);
    EXPECT_EQ(info.activeChannels, 16);
    EXPECT_EQ(info.map, expected);
    EXPECT_EQ(info.map, defaultAtmos916Layout());
}

TEST(ChannelLayout, FallsBackToAtmos916WhenUnavailableOrUnsupported)
{
    auto nullResult = mapCoreAudioLabels(nullptr, 0);
    EXPECT_FALSE(nullResult.fromDevice);
    EXPECT_EQ(nullResult.activeChannels, 16);
    EXPECT_EQ(nullResult.map, defaultAtmos916Layout());

    const std::array<uint32_t, 4> unknownLabels = { 0xFFFFFFFFu, 0u, 9999u, 0xFFFFFFFFu };
    auto unknownResult = mapCoreAudioLabels(unknownLabels.data(), 4);
    EXPECT_FALSE(unknownResult.fromDevice);
    EXPECT_EQ(unknownResult.activeChannels, 16);
    EXPECT_EQ(unknownResult.map, defaultAtmos916Layout());
}

TEST(ChannelLayout, RejectsSequentialOneToSixteenPlaceholderAndMapsRealBlackHoleOutput)
{
    // BlackHole 16ch ScopeInput reports sequential 1..16 channel numbers as CoreAudio labels,
    // which would misroute slots 6..15 (turning BL/BR/LW/RW/TSR into INVALID '?').
    const std::array<uint32_t, 16> seqPlaceholder = {
        1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16
    };
    auto res = mapCoreAudioLabels(seqPlaceholder.data(), static_cast<int>(seqPlaceholder.size()));
    EXPECT_FALSE(res.fromDevice);
    EXPECT_EQ(res.activeChannels, 16);
    EXPECT_EQ(res.map, defaultAtmos916Layout());
    for (int i = 0; i < 16; ++i)
        EXPECT_NE(res.map[i], Channel::INVALID) << "Slot " << i << " became INVALID";
}

TEST(ChannelLayout, MapsAlternateCoreAudioLabels)
{
    EXPECT_EQ(channelFromCoreAudioLabel(16), Channel::TBL);  // TopBackLeft
    EXPECT_EQ(channelFromCoreAudioLabel(18), Channel::TBR);  // TopBackRight
    EXPECT_EQ(channelFromCoreAudioLabel(55), Channel::SL);   // LeftSideSurround
    EXPECT_EQ(channelFromCoreAudioLabel(56), Channel::SR);   // RightSideSurround
    EXPECT_EQ(channelFromCoreAudioLabel(63), Channel::BL);   // LeftBackSurround
    EXPECT_EQ(channelFromCoreAudioLabel(64), Channel::BR);   // RightBackSurround
    EXPECT_EQ(channelFromCoreAudioLabel(0),  Channel::INVALID);
    EXPECT_EQ(channelFromCoreAudioLabel(0xFFFFFFFFu), Channel::INVALID);
}

TEST(ChannelLayout, ChannelRouterDefaultsToAtmos916)
{
    ChannelRouter router;
    const auto expected = defaultAtmos916Layout();
    for (int i = 0; i < MAX_CHANNELS; ++i)
        EXPECT_EQ(router.channelFor(i), expected[i]);
    EXPECT_EQ(router.numMapped(), MAX_CHANNELS);
}

// ---------------------------------------------------------------------------
// 3. End-to-end NUOLSEngine per-channel routing
// ---------------------------------------------------------------------------

TEST(ChannelLayout, NUOLSEngineRoutesAll16AtmosSlotsToMatchingChannelHRIR)
{
    const auto layout = defaultAtmos916Layout();

    // Load a unique impulse-delay signature per Channel:
    // L ear delta at sample (1 + chIdx), R ear delta at sample (20 + chIdx).
    auto loadUniqueHRIRs = [](NUOLSEngine& eng) {
        for (const auto& info : SPEAKER_TABLE) {
            if (info.isLFE) continue;
            int idx = static_cast<int>(info.channel);
            auto hL = impulseAt(BUFFER_FRAMES, 1 + idx, 1.0f);
            auto hR = impulseAt(BUFFER_FRAMES, 20 + idx, 0.5f);
            eng.loadHRIR(info.channel, hL.data(), hR.data(), BUFFER_FRAMES);
        }
    };

    for (int slot = 0; slot < MAX_CHANNELS; ++slot) {
        NUOLSEngine eng(BUFFER_FRAMES, 1, 48000);
        loadUniqueHRIRs(eng);

        std::array<std::array<float, BUFFER_FRAMES>, MAX_CHANNELS> inBufs{};
        std::array<const float*, MAX_CHANNELS> inPtrs{};
        for (int i = 0; i < MAX_CHANNELS; ++i) {
            inBufs[i].fill(0.0f);
            inPtrs[i] = inBufs[i].data();
        }
        std::vector<float> out(2 * BUFFER_FRAMES, 0.0f);

        Channel expectedCh = layout[slot];
        if (expectedCh == Channel::LFE) {
            // 30Hz sine in LFE slot must pass LPF+172-sample delay to both L and R
            int total = 0;
            for (int b = 0; b < 4; ++b) {
                for (int f = 0; f < BUFFER_FRAMES; ++f)
                    inBufs[slot][f] = std::sin(2.0f * 3.14159265f * 30.0f * (total + f) / 48000.0f);
                eng.process(inPtrs.data(), out.data(), MAX_CHANNELS);
                total += BUFFER_FRAMES;
            }
            std::vector<float> L, R;
            splitLR(out.data(), BUFFER_FRAMES, L, R);
            EXPECT_GT(maxAbs(L), 0.1f) << "LFE slot " << slot;
            EXPECT_GT(maxAbs(R), 0.1f) << "LFE slot " << slot;
            continue;
        }

        // Inject unit impulse at frame 0 into slot `slot`
        inBufs[slot][0] = 1.0f;
        eng.process(inPtrs.data(), out.data(), MAX_CHANNELS);

        std::vector<float> L, R;
        splitLR(out.data(), BUFFER_FRAMES, L, R);

        int expectedIdx = static_cast<int>(expectedCh);
        int expectedSampleL = 1 + expectedIdx;
        int expectedSampleR = 20 + expectedIdx;

        EXPECT_NEAR(L[expectedSampleL], 1.0f, 1e-3f)
            << "Slot " << slot << " (" << channelName(expectedCh) << ") L ear";
        EXPECT_NEAR(R[expectedSampleR], 0.5f, 1e-3f)
            << "Slot " << slot << " (" << channelName(expectedCh) << ") R ear";

        for (int f = 0; f < BUFFER_FRAMES; ++f) {
            if (f != expectedSampleL)
                EXPECT_NEAR(L[f], 0.0f, 1e-4f) << "Unexpected L energy at f=" << f << " slot=" << slot;
            if (f != expectedSampleR)
                EXPECT_NEAR(R[f], 0.0f, 1e-4f) << "Unexpected R energy at f=" << f << " slot=" << slot;
        }
    }
}

TEST(ChannelLayout, NUOLSEngineCustomChannelMapRoutesLFEAndChannelsByLabel)
{
    // Permute layout: move LFE to slot 7, LW to slot 3, FL to slot 15
    ChannelMap custom = defaultAtmos916Layout();
    custom[3]  = Channel::LW;
    custom[7]  = Channel::LFE;
    custom[15] = Channel::FL;
    custom[0]  = Channel::TBR;

    NUOLSEngine eng(BUFFER_FRAMES, 1, 48000);
    eng.setChannelMap(custom);

    for (const auto& info : SPEAKER_TABLE) {
        if (info.isLFE) continue;
        int idx = static_cast<int>(info.channel);
        auto hL = impulseAt(BUFFER_FRAMES, 1 + idx, 1.0f);
        auto hR = impulseAt(BUFFER_FRAMES, 20 + idx, 0.5f);
        eng.loadHRIR(info.channel, hL.data(), hR.data(), BUFFER_FRAMES);
    }

    auto makeSilentInputs = [](std::array<std::array<float, BUFFER_FRAMES>, MAX_CHANNELS>& bufs,
                               std::array<const float*, MAX_CHANNELS>& ptrs) {
        for (int i = 0; i < MAX_CHANNELS; ++i) {
            bufs[i].fill(0.0f);
            ptrs[i] = bufs[i].data();
        }
    };

    // 1. Slot 3 (LW) must use LW's HRIR, NOT LFE bypass
    {
        std::array<std::array<float, BUFFER_FRAMES>, MAX_CHANNELS> bufs;
        std::array<const float*, MAX_CHANNELS> ptrs;
        makeSilentInputs(bufs, ptrs);
        bufs[3][0] = 1.0f;
        std::vector<float> out(2 * BUFFER_FRAMES, 0.0f);
        eng.process(ptrs.data(), out.data(), MAX_CHANNELS);

        std::vector<float> L, R;
        splitLR(out.data(), BUFFER_FRAMES, L, R);
        int lwIdx = static_cast<int>(Channel::LW);
        EXPECT_NEAR(L[1 + lwIdx], 1.0f, 1e-3f);
        EXPECT_NEAR(R[20 + lwIdx], 0.5f, 1e-3f);
    }

    // 2. Slot 15 (FL) must use FL's HRIR
    {
        std::array<std::array<float, BUFFER_FRAMES>, MAX_CHANNELS> bufs;
        std::array<const float*, MAX_CHANNELS> ptrs;
        makeSilentInputs(bufs, ptrs);
        bufs[15][0] = 1.0f;
        std::vector<float> out(2 * BUFFER_FRAMES, 0.0f);
        eng.process(ptrs.data(), out.data(), MAX_CHANNELS);

        std::vector<float> L, R;
        splitLR(out.data(), BUFFER_FRAMES, L, R);
        int flIdx = static_cast<int>(Channel::FL);
        EXPECT_NEAR(L[1 + flIdx], 1.0f, 1e-3f);
        EXPECT_NEAR(R[20 + flIdx], 0.5f, 1e-3f);
    }

    // 3. Slot 7 (LFE in non-3 slot) must apply LPF + delay (passes 30Hz, attenuates 2kHz)
    {
        std::array<std::array<float, BUFFER_FRAMES>, MAX_CHANNELS> bufs;
        std::array<const float*, MAX_CHANNELS> ptrs;
        makeSilentInputs(bufs, ptrs);
        std::vector<float> out(2 * BUFFER_FRAMES, 0.0f);

        int total = 0;
        for (int b = 0; b < 4; ++b) {
            for (int f = 0; f < BUFFER_FRAMES; ++f)
                bufs[7][f] = std::sin(2.0f * 3.14159265f * 30.0f * (total + f) / 48000.0f);
            eng.process(ptrs.data(), out.data(), MAX_CHANNELS);
            total += BUFFER_FRAMES;
        }
        std::vector<float> L, R;
        splitLR(out.data(), BUFFER_FRAMES, L, R);
        EXPECT_GT(maxAbs(L), 0.1f);
        EXPECT_GT(maxAbs(R), 0.1f);

        // Now 2kHz steady-state must be attenuated < 0.01
        for (int b = 0; b < 9; ++b) {
            for (int f = 0; f < BUFFER_FRAMES; ++f)
                bufs[7][f] = std::sin(2.0f * 3.14159265f * 2000.0f * (total + f) / 48000.0f);
            out.assign(2 * BUFFER_FRAMES, 0.0f);
            eng.process(ptrs.data(), out.data(), MAX_CHANNELS);
            total += BUFFER_FRAMES;
        }
        splitLR(out.data(), BUFFER_FRAMES, L, R);
        EXPECT_LT(maxAbs(L), 0.01f);
        EXPECT_LT(maxAbs(R), 0.01f);
    }
}
