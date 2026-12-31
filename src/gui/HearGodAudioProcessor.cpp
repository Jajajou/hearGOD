#include "HearGodAudioProcessor.h"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace hearGOD {

HearGodAudioProcessor::HearGodAudioProcessor(AudioConfig cfg)
    : config_(std::move(cfg))
    , currentEngine_(std::make_shared<NUOLSEngine>(config_.bufferFrames, 4, 48000))
    , currentEQ_(std::make_shared<BiquadChain>())
    , rtEngine_(currentEngine_.get())
    , rtEQ_(currentEQ_.get())
    , stereoEqMode_(config_.stereoEqMode)
    , stereoGain_(juce::Decibels::decibelsToGain(config_.masterGainDb))
    , swapLR_(config_.swapLR)
    , aliveFlag_(std::make_shared<std::atomic<bool>>(true))
    , limiter_(48000.0)
{
    currentEngine_->setChannelMap(channelMap_);
}

HearGodAudioProcessor::~HearGodAudioProcessor()
{
    if (aliveFlag_)
        aliveFlag_->store(false, std::memory_order_release);

    std::lock_guard<std::mutex> lock(controlMutex_);
    rtEngine_.store(nullptr, std::memory_order_seq_cst);
    rtEQ_.store(nullptr, std::memory_order_seq_cst);
    currentEngine_.reset();
    currentEQ_.reset();
    retiredEngines_.clear();
    retiredEQs_.clear();
}

void HearGodAudioProcessor::setEngine(std::shared_ptr<NUOLSEngine> engine)
{
    std::shared_ptr<NUOLSEngine> old;
    {
        std::lock_guard<std::mutex> lock(controlMutex_);
        if (engine)
            engine->setChannelMap(channelMap_);
        old = std::move(currentEngine_);
        currentEngine_ = std::move(engine);
        rtEngine_.store(currentEngine_.get(), std::memory_order_seq_cst);

        const uint64_t seq = callbackSeq_.load(std::memory_order_seq_cst);
        if (old && (seq & 1ULL) != 0ULL) {
            retiredEngines_.push_back({ std::move(old), seq + 1ULL });
        }
        pruneRetiredLocked();
    }
    // If callback was idle (even seq), `old` is destroyed here on control thread.
}

void HearGodAudioProcessor::setChannelMap(const ChannelMap& map)
{
    std::lock_guard<std::mutex> lock(controlMutex_);
    channelMap_ = map;
    if (currentEngine_)
        currentEngine_->setChannelMap(map);
}

void HearGodAudioProcessor::setEQ(std::shared_ptr<BiquadChain> eq)
{
    std::shared_ptr<BiquadChain> old;
    {
        std::lock_guard<std::mutex> lock(controlMutex_);
        old = std::move(currentEQ_);
        currentEQ_ = std::move(eq);
        rtEQ_.store(currentEQ_.get(), std::memory_order_seq_cst);

        const uint64_t seq = callbackSeq_.load(std::memory_order_seq_cst);
        if (old && (seq & 1ULL) != 0ULL) {
            retiredEQs_.push_back({ std::move(old), seq + 1ULL });
        }
        pruneRetiredLocked();
    }
}

void HearGodAudioProcessor::pruneRetiredLocked()
{
    const uint64_t nowSeq = callbackSeq_.load(std::memory_order_seq_cst);

    auto pruneVec = [nowSeq](auto& vec) {
        size_t write = 0;
        for (size_t i = 0; i < vec.size(); ++i) {
            if (nowSeq < vec[i].safeSeq) {
                if (write != i) vec[write] = std::move(vec[i]);
                ++write;
            }
        }
        vec.resize(write);
    };

    pruneVec(retiredEngines_);
    pruneVec(retiredEQs_);
}

void HearGodAudioProcessor::pruneRetired()
{
    std::lock_guard<std::mutex> lock(controlMutex_);
    pruneRetiredLocked();
}

void HearGodAudioProcessor::setConfiguredDeviceNames(const juce::String& inName,
                                                   const juce::String& outName)
{
    std::lock_guard<std::mutex> lock(controlMutex_);
    configuredInName_         = inName.trim();
    configuredOutName_        = outName.trim();
    hasConfiguredDeviceNames_ = true;
    deviceLoopbackBlocked_.store(
        isSameAudioDeviceName(configuredInName_.toStdString(),
                              configuredOutName_.toStdString()),
        std::memory_order_release);
}

bool HearGodAudioProcessor::isLoopbackDevice(const juce::AudioIODevice* device,
                                             const juce::String& inName,
                                             const juce::String& outName)
{
    if (inName.isNotEmpty() || outName.isNotEmpty())
        return isSameAudioDeviceName(inName.toStdString(), outName.toStdString());

    if (!device) return false;

    const int inBits  = device->getActiveInputChannels().countNumberOfSetBits();
    const int outBits = device->getActiveOutputChannels().countNumberOfSetBits();
    if (inBits == 0 || outBits == 0) return false;

    const juce::String name = device->getName().trim();
    if (name.isEmpty()) return false;

    const int sep = name.indexOf(", ");
    if (sep < 0) {
        // Standalone fallback when caller did not provide separate configured names.
        return true;
    }

    const juce::String inPart  = name.substring(0, sep).trim();
    const juce::String outPart = name.substring(sep + 2).trim();
    return inPart.isNotEmpty() && inPart == outPart;
}

void HearGodAudioProcessor::audioDeviceAboutToStart(juce::AudioIODevice* device)
{
    for (auto& a : metrics_.inputPeak) a.store(0.0f);
    metrics_.binauralPeakL.store(0.0f);
    metrics_.binauralPeakR.store(0.0f);

    bool loopback = false;
    {
        std::lock_guard<std::mutex> lock(controlMutex_);
        if (hasConfiguredDeviceNames_) {
            loopback = isSameAudioDeviceName(configuredInName_.toStdString(),
                                             configuredOutName_.toStdString());
        } else {
            loopback = isLoopbackDevice(device);
        }
    }
    deviceLoopbackBlocked_.store(loopback, std::memory_order_release);
    limiter_.reset();

    if (device) {
        const double newSR = device->getCurrentSampleRate();
        if (newSR > 0.0) {
            limiter_.prepare(newSR);
            const double prevSR = currentSampleRate_.exchange(newSR, std::memory_order_acq_rel);
            if (std::abs(newSR - prevSR) > 0.5 && onSampleRateChanged) {
                auto* mm = juce::MessageManager::getInstanceWithoutCreating();
                if (mm != nullptr && !mm->isThisTheMessageThread()) {
                    auto alive = aliveFlag_;
                    juce::MessageManager::callAsync([this, alive, newSR] {
                        if (alive->load(std::memory_order_acquire) && onSampleRateChanged)
                            onSampleRateChanged(newSR);
                    });
                } else {
                    onSampleRateChanged(newSR);
                }
            }
        }
    }
}

void HearGodAudioProcessor::audioDeviceStopped()
{
    deviceLoopbackBlocked_.store(false, std::memory_order_release);
    pruneRetired();
}

void HearGodAudioProcessor::audioDeviceIOCallbackWithContext(
    const float* const* inputChannelData,
    int numInputChannels,
    float* const* outputChannelData,
    int numOutputChannels,
    int numSamples,
    const juce::AudioIODeviceCallbackContext& context)
{
    (void)context;
    if (numSamples <= 0 || !outputChannelData || numOutputChannels <= 0) return;

    struct CallbackScope {
        std::atomic<uint64_t>& seq;
        explicit CallbackScope(std::atomic<uint64_t>& s) noexcept : seq(s) {
            seq.fetch_add(1, std::memory_order_seq_cst);
        }
        ~CallbackScope() noexcept {
            seq.fetch_add(1, std::memory_order_seq_cst);
        }
    } scope(callbackSeq_);

    if (isLoopbackBlocked()) {
        for (int c = 0; c < numOutputChannels; ++c) {
            if (outputChannelData[c])
                std::memset(outputChannelData[c], 0, static_cast<size_t>(numSamples) * sizeof(float));
        }
        metrics_.binauralPeakL.store(0.0f, std::memory_order_relaxed);
        metrics_.binauralPeakR.store(0.0f, std::memory_order_relaxed);
        return;
    }

    NUOLSEngine* eng = rtEngine_.load(std::memory_order_seq_cst);
    BiquadChain* eq  = rtEQ_.load(std::memory_order_seq_cst);
    const bool stereoEq = stereoEqMode_.load(std::memory_order_relaxed);
    const bool swapLR   = swapLR_.load(std::memory_order_relaxed);
    const int ch        = std::min(std::max(numInputChannels, 0), MAX_CHANNELS);

    std::array<float, MAX_CHANNELS> inPeaks{};
    float outPeakL = 0.0f;
    float outPeakR = 0.0f;
    float* out = interleavedOut_.data();

    for (int offset = 0; offset < numSamples; offset += MAX_BUFFER_FRAMES) {
        const int chunkFrames = std::min(numSamples - offset, MAX_BUFFER_FRAMES);

        for (int c = 0; c < ch; ++c) {
            chunkInPtrs_[c] = (inputChannelData && inputChannelData[c])
                ? (inputChannelData[c] + offset)
                : nullptr;
            if (chunkInPtrs_[c])
                inPeaks[c] = std::max(inPeaks[c], computePeak(chunkInPtrs_[c], chunkFrames));
        }

        if (stereoEq) {
            const float* inL = (ch > 0) ? chunkInPtrs_[0] : nullptr;
            const float* inR = (ch > 1) ? chunkInPtrs_[1] : nullptr;
            const float gain = stereoGain_.load(std::memory_order_relaxed);
            for (int f = 0; f < chunkFrames; ++f) {
                out[2 * f]     = inL ? inL[f] * gain : 0.0f;
                out[2 * f + 1] = inR ? inR[f] * gain : 0.0f;
            }
        } else if (eng) {
            eng->processFrames(chunkInPtrs_.data(), out, ch, chunkFrames);
        } else {
            std::memset(out, 0, static_cast<size_t>(chunkFrames) * 2 * sizeof(float));
        }

        if (eq && !eq->isEmpty())
            eq->processStereoInterleaved(out, chunkFrames);

        if (swapLR) {
            for (int f = 0; f < chunkFrames; ++f)
                std::swap(out[2 * f], out[2 * f + 1]);
        }

        // Ear safety: sanitize NaN/Inf and limit stereo output to <= 0 dBFS.
        limiter_.processStereoInterleaved(out, chunkFrames);

        if (numOutputChannels >= 2) {
            float* outL = outputChannelData[0] ? (outputChannelData[0] + offset) : nullptr;
            float* outR = outputChannelData[1] ? (outputChannelData[1] + offset) : nullptr;
            if (outL && outR) {
                for (int f = 0; f < chunkFrames; ++f) {
                    outL[f] = out[2 * f];
                    outR[f] = out[2 * f + 1];
                }
                outPeakL = std::max(outPeakL, computePeak(outL, chunkFrames));
                outPeakR = std::max(outPeakR, computePeak(outR, chunkFrames));

                if (auto fn = waveformSinkFn_.load(std::memory_order_acquire)) {
                    void* obj = waveformSinkObj_.load(std::memory_order_acquire);
                    for (int f = 0; f < chunkFrames; ++f)
                        waveMonoBuf_[f] = (outL[f] + outR[f]) * 0.5f;
                    fn(obj, waveMonoBuf_.data(), chunkFrames);
                }
            }
            for (int c = 2; c < numOutputChannels; ++c) {
                if (outputChannelData[c])
                    std::memset(outputChannelData[c] + offset, 0,
                                sizeof(float) * static_cast<size_t>(chunkFrames));
            }
        } else if (outputChannelData[0]) {
            float* outMono = outputChannelData[0] + offset;
            for (int f = 0; f < chunkFrames; ++f)
                outMono[f] = 0.5f * (out[2 * f] + out[2 * f + 1]);
            outPeakL = std::max(outPeakL, computePeak(outMono, chunkFrames));
            outPeakR = outPeakL;
        }
    }

    for (int c = 0; c < ch; ++c) {
        if (inputChannelData && inputChannelData[c])
            metrics_.inputPeak[c].store(inPeaks[c], std::memory_order_relaxed);
    }
    metrics_.binauralPeakL.store(outPeakL, std::memory_order_relaxed);
    metrics_.binauralPeakR.store(outPeakR, std::memory_order_relaxed);
}

float HearGodAudioProcessor::computePeak(const float* buf, int n) const noexcept
{
    float peak = 0.0f;
    for (int i = 0; i < n; ++i)
        peak = std::max(peak, std::abs(sanitizeSample(buf[i])));
    return peak;
}

} // namespace hearGOD
