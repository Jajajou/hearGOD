// Ear safety tests — HG-5
// Covers:
//   a) Loopback device blocking (input == output)
//   b) Output peak limiter (<= 0 dBFS) & IEEE-754 bit-level NaN/Inf sanitizer
//   c) RT-safe concurrent setEngine / setEQ swaps without audio-thread destruction
//   d) Sample rate change detection & callback notification
//   e) Variable block size handling (64, 128, 256, 300, 512, 1024, 1536)

#include <gtest/gtest.h>
#include "hearGOD/output_limiter.h"
#include "hearGOD/nuols_engine.h"
#include "hearGOD/biquad_chain.h"
#include "hearGOD/portaudio_backend.h"
#include "hearGOD/types.h"
#include "HearGodAudioProcessor.h"

#include <array>
#include <atomic>
#include <cmath>
#include <cstring>
#include <memory>
#include <thread>
#include <vector>

using namespace hearGOD;

namespace {

float makeFloatFromBits(uint32_t bits) noexcept
{
    float f = 0.0f;
    std::memcpy(&f, &bits, sizeof(f));
    return f;
}

std::shared_ptr<NUOLSEngine> makeTestEngine(int blockSize = BUFFER_FRAMES, int sr = 48000)
{
    auto eng = std::make_shared<NUOLSEngine>(blockSize, 2, sr);
    std::vector<float> h(blockSize, 0.0f);
    h[0] = 1.0f;
    for (int c = 0; c < 8; ++c) {
        auto ch = static_cast<Channel>(c);
        if (ch == Channel::LFE) continue;
        eng->loadHRIR(ch, h.data(), h.data(), static_cast<int>(h.size()));
    }
    return eng;
}

class MockAudioIODevice final : public juce::AudioIODevice {
public:
    MockAudioIODevice(juce::String name, double sr, int bufSize, int inCh, int outCh)
        : juce::AudioIODevice(name, "MockCoreAudio")
        , sampleRate_(sr)
        , bufferSize_(bufSize)
    {
        for (int i = 0; i < inCh; ++i) inBits_.setBit(i);
        for (int i = 0; i < outCh; ++i) outBits_.setBit(i);
    }

    juce::StringArray getOutputChannelNames() override { return { "Out L", "Out R" }; }
    juce::StringArray getInputChannelNames() override { return { "In 1", "In 2" }; }
    juce::Array<double> getAvailableSampleRates() override { return { 44100.0, 48000.0, 96000.0 }; }
    juce::Array<int> getAvailableBufferSizes() override { return { 64, 128, 256, 512, 1024 }; }
    int getDefaultBufferSize() override { return 256; }
    juce::String open(const juce::BigInteger&, const juce::BigInteger&, double, int) override { return {}; }
    void close() override {}
    bool isOpen() override { return true; }
    void start(juce::AudioIODeviceCallback*) override {}
    void stop() override {}
    bool isPlaying() override { return true; }
    juce::String getLastError() override { return {}; }
    int getCurrentBufferSizeSamples() override { return bufferSize_; }
    double getCurrentSampleRate() override { return sampleRate_; }
    int getCurrentBitDepth() override { return 32; }
    juce::BigInteger getActiveOutputChannels() const override { return outBits_; }
    juce::BigInteger getActiveInputChannels() const override { return inBits_; }
    int getOutputLatencyInSamples() override { return 0; }
    int getInputLatencyInSamples() override { return 0; }

private:
    double sampleRate_;
    int bufferSize_;
    juce::BigInteger inBits_;
    juce::BigInteger outBits_;
};

} // namespace

// ---------------------------------------------------------------------------
// 1. OutputLimiter + IEEE-754 NaN/Inf sanitizer
// ---------------------------------------------------------------------------

TEST(EarSafetyLimiter, SanitizesNaNAndInfUnderFastMath)
{
    const float qnan = makeFloatFromBits(0x7FC00000u);
    const float nnan = makeFloatFromBits(0xFFC00000u);
    const float pinf = makeFloatFromBits(0x7F800000u);
    const float ninf = makeFloatFromBits(0xFF800000u);

    EXPECT_TRUE(isNonFiniteBits(qnan));
    EXPECT_TRUE(isNonFiniteBits(nnan));
    EXPECT_TRUE(isNonFiniteBits(pinf));
    EXPECT_TRUE(isNonFiniteBits(ninf));
    EXPECT_FALSE(isNonFiniteBits(0.0f));
    EXPECT_FALSE(isNonFiniteBits(-1.0f));

    EXPECT_EQ(sanitizeSample(qnan), 0.0f);
    EXPECT_EQ(sanitizeSample(nnan), 0.0f);
    EXPECT_EQ(sanitizeSample(pinf), 0.0f);
    EXPECT_EQ(sanitizeSample(ninf), 0.0f);

    OutputLimiter limiter(48000.0);
    std::vector<float> buf = {
        qnan, 0.5f,
        pinf, ninf,
        nnan, -0.25f,
        0.5f, 0.5f
    };

    limiter.processStereoInterleaved(buf.data(), 4);

    for (float s : buf) {
        ASSERT_FALSE(isNonFiniteBits(s));
        EXPECT_LE(std::abs(s), 1.0f);
    }
    EXPECT_FLOAT_EQ(buf[0], 0.0f);
    EXPECT_FLOAT_EQ(buf[2], 0.0f);
    EXPECT_FLOAT_EQ(buf[3], 0.0f);
    EXPECT_FLOAT_EQ(buf[4], 0.0f);
    EXPECT_NEAR(buf[6], 0.5f, 1e-5f);
    EXPECT_NEAR(buf[7], 0.5f, 1e-5f);
}

TEST(EarSafetyLimiter, ClampsPlus30dBAndPlus40dBSpikesToZeroDbfs)
{
    OutputLimiter limiter(48000.0);
    constexpr int frames = 512;
    std::vector<float> buf(frames * 2, 0.0f);

    // Instantaneous +30 dB (~31.62) and +40 dB (100.0) spikes
    for (int f = 0; f < 32; ++f) {
        buf[2 * f]     = (f % 2 == 0) ? 31.622776f : -100.0f;
        buf[2 * f + 1] = (f % 2 == 0) ? 10.0f : -31.622776f;
    }
    for (int f = 32; f < frames; ++f) {
        buf[2 * f]     = 0.25f * std::sin(2.0f * 3.14159265f * 440.0f * f / 48000.0f);
        buf[2 * f + 1] = 0.25f * std::cos(2.0f * 3.14159265f * 440.0f * f / 48000.0f);
    }

    limiter.processStereoInterleaved(buf.data(), frames);

    for (float s : buf) {
        ASSERT_FALSE(isNonFiniteBits(s));
        EXPECT_LE(std::abs(s), 1.0f);
    }
}

TEST(EarSafetyLimiter, PassesNormalAudioUntouched)
{
    OutputLimiter limiter(48000.0);
    constexpr int frames = 256;
    std::vector<float> buf(frames * 2);
    std::vector<float> expected(frames * 2);
    for (int f = 0; f < frames; ++f) {
        float l = 0.7f * std::sin(2.0f * 3.14159265f * 1000.0f * f / 48000.0f);
        float r = 0.6f * std::cos(2.0f * 3.14159265f * 1000.0f * f / 48000.0f);
        buf[2 * f]     = expected[2 * f]     = l;
        buf[2 * f + 1] = expected[2 * f + 1] = r;
    }

    limiter.processStereoInterleaved(buf.data(), frames);

    for (int i = 0; i < frames * 2; ++i)
        EXPECT_NEAR(buf[i], expected[i], 1e-6f);
}

// ---------------------------------------------------------------------------
// 2. RT-safe concurrent setEngine / setEQ swaps
// ---------------------------------------------------------------------------

TEST(EarSafetySwap, ConcurrentEngineAndEQSwapsNeverDestroyOnAudioThread)
{
    AudioConfig cfg;
    cfg.bufferFrames = BUFFER_FRAMES;
    cfg.masterGainDb = 0.0f;
    HearGodAudioProcessor proc(cfg);
    proc.setEngine(makeTestEngine());

    std::atomic<bool> running{true};
    std::atomic<std::thread::id> audioTid{};
    std::atomic<int> destroyedOnAudioThread{0};
    std::atomic<int> enginesDestroyed{0};
    std::atomic<int> eqsDestroyed{0};
    std::atomic<int> badOutputSamples{0};
    std::atomic<int> callbacksRun{0};

    std::thread audioThread([&] {
        audioTid.store(std::this_thread::get_id(), std::memory_order_release);

        std::array<std::array<float, BUFFER_FRAMES>, 8> inBufs{};
        std::array<const float*, 8> inPtrs{};
        for (int c = 0; c < 8; ++c) {
            inBufs[c].fill(0.2f);
            inPtrs[c] = inBufs[c].data();
        }
        std::array<float, BUFFER_FRAMES> outL{}, outR{};
        float* outPtrs[2] = { outL.data(), outR.data() };
        juce::AudioIODeviceCallbackContext ctx{};

        while (running.load(std::memory_order_acquire)) {
            proc.audioDeviceIOCallbackWithContext(
                inPtrs.data(), 8, outPtrs, 2, BUFFER_FRAMES, ctx);
            for (int f = 0; f < BUFFER_FRAMES; ++f) {
                if (isNonFiniteBits(outL[f]) || isNonFiniteBits(outR[f]) ||
                    std::abs(outL[f]) > 1.0f || std::abs(outR[f]) > 1.0f) {
                    badOutputSamples.fetch_add(1, std::memory_order_relaxed);
                }
            }
            callbacksRun.fetch_add(1, std::memory_order_relaxed);
        }
    });

    while (callbacksRun.load(std::memory_order_acquire) < 5)
        std::this_thread::yield();

    constexpr int kSwaps = 250;
    for (int i = 0; i < kSwaps; ++i) {
        auto h = std::vector<float>(BUFFER_FRAMES, 0.0f);
        h[0] = 0.5f;
        auto* rawEng = new NUOLSEngine(BUFFER_FRAMES, 2, 48000);
        rawEng->loadHRIR(Channel::FL, h.data(), h.data(), BUFFER_FRAMES);
        rawEng->loadHRIR(Channel::FR, h.data(), h.data(), BUFFER_FRAMES);

        std::shared_ptr<NUOLSEngine> eng(rawEng, [&](NUOLSEngine* p) {
            if (std::this_thread::get_id() == audioTid.load(std::memory_order_acquire))
                destroyedOnAudioThread.fetch_add(1, std::memory_order_relaxed);
            enginesDestroyed.fetch_add(1, std::memory_order_relaxed);
            delete p;
        });
        proc.setEngine(std::move(eng));

        auto* rawEq = new BiquadChain();
        rawEq->setFilters({ makeBiquad(FilterType::PEAK, 1000.0f, 3.0f, 1.0f, 48000.0f) });
        std::shared_ptr<BiquadChain> eq(rawEq, [&](BiquadChain* p) {
            if (std::this_thread::get_id() == audioTid.load(std::memory_order_acquire))
                destroyedOnAudioThread.fetch_add(1, std::memory_order_relaxed);
            eqsDestroyed.fetch_add(1, std::memory_order_relaxed);
            delete p;
        });
        proc.setEQ(std::move(eq));
    }

    running.store(false, std::memory_order_release);
    audioThread.join();
    proc.audioDeviceStopped();

    // Replace with plain instances to release the final tracked ones on producer thread.
    proc.setEngine(makeTestEngine());
    proc.setEQ(std::make_shared<BiquadChain>());
    proc.pruneRetired();

    EXPECT_EQ(destroyedOnAudioThread.load(), 0);
    EXPECT_EQ(badOutputSamples.load(), 0);
    EXPECT_EQ(enginesDestroyed.load(), kSwaps);
    EXPECT_EQ(eqsDestroyed.load(), kSwaps);
}

// ---------------------------------------------------------------------------
// 3. Variable block sizes (NUOLSEngine, BiquadChain, HearGodAudioProcessor)
// ---------------------------------------------------------------------------

TEST(EarSafetyBlockSize, EngineProcessesArbitraryFrameCountsWithoutGarbage)
{
    const std::vector<int> blockSizes = { 64, 128, 256, 300, 512, 1024 };

    for (int bs : blockSizes) {
        auto eng = makeTestEngine(BUFFER_FRAMES, 48000);

        std::vector<std::vector<float>> in(8, std::vector<float>(bs, 0.0f));
        std::vector<const float*> inPtrs(8);
        for (int c = 0; c < 8; ++c) inPtrs[c] = in[c].data();

        std::vector<float> out(2 * bs, 999.0f);

        int sampleCounter = 0;
        float tailEnergy = 0.0f;
        for (int block = 0; block < 10; ++block) {
            for (int f = 0; f < bs; ++f) {
                in[0][f] = 0.5f * std::sin(2.0f * 3.14159265f * 440.0f * (sampleCounter + f) / 48000.0f);
            }
            sampleCounter += bs;

            std::fill(out.begin(), out.end(), 999.0f);
            eng->processFrames(inPtrs.data(), out.data(), 8, bs);

            for (int i = 0; i < 2 * bs; ++i) {
                ASSERT_FALSE(isNonFiniteBits(out[i])) << "blockSize=" << bs << " idx=" << i;
                ASSERT_LT(std::abs(out[i]), 10.0f) << "sentinel not overwritten at blockSize=" << bs;
            }
            if (block >= 5) {
                for (float s : out) tailEnergy += s * s;
            }
        }
        EXPECT_GT(tailEnergy, 0.1f) << "No audio passed at blockSize=" << bs;
    }
}

TEST(EarSafetyBlockSize, ProcessorHandlesVariableAndOversizedBlocksSafely)
{
    AudioConfig cfg;
    cfg.bufferFrames = BUFFER_FRAMES;
    cfg.masterGainDb = 0.0f;
    HearGodAudioProcessor proc(cfg);
    proc.setEngine(makeTestEngine());

    auto eq = std::make_shared<BiquadChain>();
    eq->setFilters({ makeBiquad(FilterType::PEAK, 1000.0f, 3.0f, 1.0f, 48000.0f) });
    proc.setEQ(eq);

    const std::vector<int> blockSizes = { 64, 128, 256, 300, 512, 1024, 1536 };
    juce::AudioIODeviceCallbackContext ctx{};

    for (int bs : blockSizes) {
        std::vector<std::vector<float>> in(8, std::vector<float>(bs, 0.25f));
        std::vector<const float*> inPtrs(8);
        for (int c = 0; c < 8; ++c) inPtrs[c] = in[c].data();

        std::vector<float> outL(bs, 999.0f), outR(bs, 999.0f);
        float* outPtrs[2] = { outL.data(), outR.data() };

        proc.audioDeviceIOCallbackWithContext(inPtrs.data(), 8, outPtrs, 2, bs, ctx);

        for (int f = 0; f < bs; ++f) {
            ASSERT_FALSE(isNonFiniteBits(outL[f])) << "bs=" << bs << " f=" << f;
            ASSERT_FALSE(isNonFiniteBits(outR[f])) << "bs=" << bs << " f=" << f;
            EXPECT_LE(std::abs(outL[f]), 1.0f) << "bs=" << bs << " f=" << f;
            EXPECT_LE(std::abs(outR[f]), 1.0f) << "bs=" << bs << " f=" << f;
        }
    }
}

TEST(EarSafetyLimiter, ProcessorSanitizesNaNAndLimitsGainSpikes)
{
    AudioConfig cfg;
    cfg.bufferFrames = BUFFER_FRAMES;
    cfg.masterGainDb = 30.0f;  // +30 dB boost
    cfg.stereoEqMode = true;
    HearGodAudioProcessor proc(cfg);

    std::array<float, BUFFER_FRAMES> inL{}, inR{}, outL{}, outR{};
    inL.fill(31.622776f);
    inR.fill(31.622776f);
    inL[0] = makeFloatFromBits(0x7FC00000u);  // NaN
    inR[1] = makeFloatFromBits(0x7F800000u);  // +Inf
    inL[2] = makeFloatFromBits(0xFF800000u);  // -Inf

    const float* inPtrs[2] = { inL.data(), inR.data() };
    float* outPtrs[2]      = { outL.data(), outR.data() };
    proc.audioDeviceIOCallbackWithContext(
        inPtrs, 2, outPtrs, 2, BUFFER_FRAMES, juce::AudioIODeviceCallbackContext{});

    for (int f = 0; f < BUFFER_FRAMES; ++f) {
        ASSERT_FALSE(isNonFiniteBits(outL[f]));
        ASSERT_FALSE(isNonFiniteBits(outR[f]));
        EXPECT_LE(std::abs(outL[f]), 1.0f);
        EXPECT_LE(std::abs(outR[f]), 1.0f);
    }

    // BiquadChain with > MAX_BUFFER_FRAMES (2048 frames)
    BiquadChain eq;
    eq.setFilters({ makeBiquad(FilterType::PEAK, 1000.0f, 3.0f, 1.0f, 48000.0f) });
    std::vector<float> bigBuf(2048 * 2, 0.25f);
    eq.processStereoInterleaved(bigBuf.data(), 2048);
    for (float s : bigBuf)
        ASSERT_FALSE(isNonFiniteBits(s));
}

TEST(EarSafetyLimiter, MasterGainWorksInStereoEqModeAndStaysBelowZeroDbfs)
{
    AudioConfig cfg;
    cfg.bufferFrames = BUFFER_FRAMES;
    cfg.masterGainDb = -20.0f;
    cfg.stereoEqMode = true;
    HearGodAudioProcessor proc(cfg);

    std::array<float, BUFFER_FRAMES> inL{}, inR{}, outL{}, outR{};
    inL.fill(0.8f);
    inR.fill(-0.4f);
    const float* inPtrs[2] = { inL.data(), inR.data() };
    float* outPtrs[2]      = { outL.data(), outR.data() };
    auto run = [&] {
        proc.audioDeviceIOCallbackWithContext(
            inPtrs, 2, outPtrs, 2, BUFFER_FRAMES, juce::AudioIODeviceCallbackContext{});
    };

    run();  // the gain from the config counts before anyone moves the slider
    EXPECT_NEAR(outL[BUFFER_FRAMES - 1], 0.08f, 1e-4f);
    EXPECT_NEAR(outR[BUFFER_FRAMES - 1], -0.04f, 1e-4f);

    proc.setMasterGainDb(0.0f);
    run();
    EXPECT_FLOAT_EQ(outL[BUFFER_FRAMES - 1], 0.8f);
    EXPECT_FLOAT_EQ(outR[BUFFER_FRAMES - 1], -0.4f);

    proc.setMasterGainDb(6.0f);  // top of the slider: the limiter must hold
    run();
    for (int f = 0; f < BUFFER_FRAMES; ++f) {
        ASSERT_FALSE(isNonFiniteBits(outL[f]));
        ASSERT_FALSE(isNonFiniteBits(outR[f]));
        EXPECT_LE(std::abs(outL[f]), 1.0f);
        EXPECT_LE(std::abs(outR[f]), 1.0f);
    }
    EXPECT_GT(outL[BUFFER_FRAMES - 1], 0.8f);
}

// ---------------------------------------------------------------------------
// 4. Loopback device guard
// ---------------------------------------------------------------------------

TEST(EarSafetyLoopback, RejectsMatchingDevicePair)
{
    EXPECT_TRUE(PortAudioBackend::isLoopbackDevicePair(0, 0));
    EXPECT_TRUE(PortAudioBackend::isLoopbackDevicePair(3, 3));
    EXPECT_FALSE(PortAudioBackend::isLoopbackDevicePair(0, 1));
    EXPECT_FALSE(PortAudioBackend::isLoopbackDevicePair(-1, -1));

    EXPECT_TRUE(isSameAudioDeviceName("BlackHole 16ch", "BlackHole 16ch"));
    EXPECT_FALSE(isSameAudioDeviceName("BlackHole 16ch", "External Headphones"));
    EXPECT_FALSE(isSameAudioDeviceName("", ""));
}

TEST(EarSafetyLoopback, ProcessorMutesOutputWhenLoopbackBlocked)
{
    AudioConfig cfg;
    cfg.masterGainDb = 0.0f;
    HearGodAudioProcessor proc(cfg);
    proc.setEngine(makeTestEngine());

    MockAudioIODevice loopbackDev("BlackHole 16ch", 48000.0, 256, 16, 2);
    proc.audioDeviceAboutToStart(&loopbackDev);
    EXPECT_TRUE(proc.isLoopbackBlocked());

    std::array<std::array<float, BUFFER_FRAMES>, 8> inBufs{};
    std::array<const float*, 8> inPtrs{};
    for (int c = 0; c < 8; ++c) {
        inBufs[c].fill(0.8f);
        inPtrs[c] = inBufs[c].data();
    }
    std::array<float, BUFFER_FRAMES> outL{}, outR{};
    outL.fill(0.5f);
    outR.fill(0.5f);
    float* outPtrs[2] = { outL.data(), outR.data() };

    proc.audioDeviceIOCallbackWithContext(
        inPtrs.data(), 8, outPtrs, 2, BUFFER_FRAMES, juce::AudioIODeviceCallbackContext{});

    for (int f = 0; f < BUFFER_FRAMES; ++f) {
        EXPECT_FLOAT_EQ(outL[f], 0.0f);
        EXPECT_FLOAT_EQ(outR[f], 0.0f);
    }

    // Switching to distinct input and output devices clears device loopback block.
    MockAudioIODevice safeDev("BlackHole 16ch, External Headphones", 48000.0, 256, 16, 2);
    proc.audioDeviceAboutToStart(&safeDev);
    EXPECT_FALSE(proc.isLoopbackBlocked());

    proc.audioDeviceIOCallbackWithContext(
        inPtrs.data(), 8, outPtrs, 2, BUFFER_FRAMES, juce::AudioIODeviceCallbackContext{});
    float energy = 0.0f;
    for (int f = 0; f < BUFFER_FRAMES; ++f) energy += outL[f] * outL[f];
    EXPECT_GT(energy, 0.1f);
}

TEST(EarSafetyLoopback, CoreAudioCombinerNameWithoutCommaIsNotFalseBlocked)
{
    AudioConfig cfg;
    cfg.masterGainDb = 0.0f;
    HearGodAudioProcessor proc(cfg);
    proc.setEngine(makeTestEngine());

    // JUCE AudioIODeviceCombiner reports only the output device name (no ", " separator).
    proc.setConfiguredDeviceNames("BlackHole 16ch", "External Headphones");
    MockAudioIODevice combinedDev("External Headphones", 48000.0, 512, 16, 2);
    proc.audioDeviceAboutToStart(&combinedDev);
    EXPECT_FALSE(proc.isLoopbackBlocked());

    std::array<std::array<float, 512>, 16> inBufs{};
    std::array<const float*, 16> inPtrs{};
    for (int c = 0; c < 16; ++c) {
        inBufs[c].fill(0.4f);
        inPtrs[c] = inBufs[c].data();
    }
    std::array<float, 512> outL{}, outR{};
    float* outPtrs[2] = { outL.data(), outR.data() };

    proc.audioDeviceIOCallbackWithContext(
        inPtrs.data(), 16, outPtrs, 2, 512, juce::AudioIODeviceCallbackContext{});
    float energy = 0.0f;
    for (int f = 0; f < 512; ++f) energy += outL[f] * outL[f];
    EXPECT_GT(energy, 0.1f);

    // Matching configured input/output must still block and mute.
    proc.setConfiguredDeviceNames("BlackHole 16ch", "BlackHole 16ch");
    MockAudioIODevice sameDev("BlackHole 16ch", 48000.0, 512, 16, 2);
    proc.audioDeviceAboutToStart(&sameDev);
    EXPECT_TRUE(proc.isLoopbackBlocked());

    outL.fill(0.5f);
    proc.audioDeviceIOCallbackWithContext(
        inPtrs.data(), 16, outPtrs, 2, 512, juce::AudioIODeviceCallbackContext{});
    for (int f = 0; f < 512; ++f)
        EXPECT_FLOAT_EQ(outL[f], 0.0f);
}

// ---------------------------------------------------------------------------
// 5. Sample rate change handling
// ---------------------------------------------------------------------------

TEST(EarSafetySampleRate, AudioDeviceAboutToStartNotifiesOnSampleRateChange)
{
    HearGodAudioProcessor proc(AudioConfig{});
    std::vector<double> reportedRates;
    proc.onSampleRateChanged = [&](double sr) {
        reportedRates.push_back(sr);
    };

    MockAudioIODevice dev48("BlackHole 16ch, Headphones", 48000.0, 256, 16, 2);
    proc.audioDeviceAboutToStart(&dev48);
    EXPECT_DOUBLE_EQ(proc.currentSampleRate(), 48000.0);
    EXPECT_TRUE(reportedRates.empty());

    MockAudioIODevice dev96("BlackHole 16ch, DAC", 96000.0, 256, 16, 2);
    proc.audioDeviceAboutToStart(&dev96);
    EXPECT_DOUBLE_EQ(proc.currentSampleRate(), 96000.0);
    ASSERT_EQ(reportedRates.size(), 1u);
    EXPECT_DOUBLE_EQ(reportedRates[0], 96000.0);

    MockAudioIODevice dev44("BlackHole 16ch, Speakers", 44100.0, 256, 16, 2);
    proc.audioDeviceAboutToStart(&dev44);
    EXPECT_DOUBLE_EQ(proc.currentSampleRate(), 44100.0);
    ASSERT_EQ(reportedRates.size(), 2u);
    EXPECT_DOUBLE_EQ(reportedRates[1], 44100.0);
}
