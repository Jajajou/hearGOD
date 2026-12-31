#pragma once
#include <juce_audio_devices/juce_audio_devices.h>
#include "hearGOD/nuols_engine.h"
#include "hearGOD/biquad_chain.h"
#include "hearGOD/output_limiter.h"
#include "hearGOD/types.h"
#include <array>
#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <vector>

namespace hearGOD {

// JUCE audio I/O callback — mirrors PortAudio callback logic.
// Owns NUOLSEngine and BiquadChain; MainComponent constructs and holds this.
class HearGodAudioProcessor : public juce::AudioIODeviceCallback
{
public:
    explicit HearGodAudioProcessor(AudioConfig cfg);
    ~HearGodAudioProcessor() override;

    // Replace engine+EQ RT-safely (called from control/message thread; audio thread
    // never allocates, locks, or drops the last std::shared_ptr).
    void setEngine(std::shared_ptr<NUOLSEngine> engine);
    void setEQ(std::shared_ptr<BiquadChain> eq);
    void setChannelMap(const ChannelMap& map);
    const ChannelMap& channelMap() const noexcept { return channelMap_; }

    // Reclaim any retired engine/EQ instances that the audio thread can no longer access.
    void pruneRetired();

    // Current config — read by UI for display.
    const AudioConfig& config() const { return config_; }

    void setMasterGainDb(float db) {
        std::lock_guard<std::mutex> lock(controlMutex_);
        config_.masterGainDb = db;
        stereoGain_.store(juce::Decibels::decibelsToGain(db), std::memory_order_relaxed);
        if (currentEngine_) currentEngine_->setMasterGainDb(db);
    }
    void setStereoEqMode(bool stereo) {
        config_.stereoEqMode = stereo;
        stereoEqMode_.store(stereo, std::memory_order_relaxed);
    }
    void setSwapLR(bool swap) {
        config_.swapLR = swap;
        swapLR_.store(swap, std::memory_order_relaxed);
    }

    // Loopback protection: block output if input and output share the same physical device.
    void setConfiguredDeviceNames(const juce::String& inName, const juce::String& outName);
    void setLoopbackBlocked(bool blocked) noexcept {
        manualLoopbackBlocked_.store(blocked, std::memory_order_release);
    }
    bool isLoopbackBlocked() const noexcept {
        return manualLoopbackBlocked_.load(std::memory_order_acquire)
            || deviceLoopbackBlocked_.load(std::memory_order_acquire);
    }
    static bool isLoopbackDevice(const juce::AudioIODevice* device,
                                 const juce::String& inName = {},
                                 const juce::String& outName = {});

    // Active device sample rate & change callback (dispatched on message thread if running).
    double currentSampleRate() const noexcept {
        return currentSampleRate_.load(std::memory_order_acquire);
    }
    std::function<void(double)> onSampleRateChanged;

    // Pointer to EQGraph::pushWaveformSamples — set from GUI thread, called on audio thread.
    // EQGraph must outlive audio device. Pass nullptr to disable.
    std::atomic<void*> waveformSinkObj_{nullptr};
    using WaveformPushFn = void(*)(void*, const float*, int);
    std::atomic<WaveformPushFn> waveformSinkFn_{nullptr};

    template<typename T>
    void setWaveformSink(T* obj, WaveformPushFn fn) {
        waveformSinkObj_.store(obj, std::memory_order_release);
        waveformSinkFn_.store(fn, std::memory_order_release);
    }

    // Metrics updated each callback.
    struct Metrics {
        std::atomic<int>   xrunCount{0};
        // Per-input-channel peaks (index = input slot, MAX_CHANNELS entries)
        std::array<std::atomic<float>, MAX_CHANNELS> inputPeak{};
        // Binaural output peaks
        std::atomic<float> binauralPeakL{0.0f};
        std::atomic<float> binauralPeakR{0.0f};
        Metrics() {
            for (auto& a : inputPeak) a.store(0.0f);
        }
    };
    const Metrics& metrics() const { return metrics_; }
    void resetXruns() noexcept { metrics_.xrunCount.store(0, std::memory_order_relaxed); }

    // juce::AudioIODeviceCallback
    void audioDeviceAboutToStart(juce::AudioIODevice* device) override;
    void audioDeviceStopped() override;
    void audioDeviceIOCallbackWithContext(const float* const* inputChannelData,
                                          int numInputChannels,
                                          float* const* outputChannelData,
                                          int numOutputChannels,
                                          int numSamples,
                                          const juce::AudioIODeviceCallbackContext& context) override;

private:
    AudioConfig config_;
    ChannelMap  channelMap_ = defaultAtmos916Layout();

    // Control-thread ownership + deferred retirement list (never touched by audio thread).
    std::mutex controlMutex_;
    std::shared_ptr<NUOLSEngine> currentEngine_;
    std::shared_ptr<BiquadChain> currentEQ_;

    template<typename T>
    struct RetiredPtr {
        std::shared_ptr<T> ptr;
        uint64_t safeSeq = 0;
    };
    std::vector<RetiredPtr<NUOLSEngine>> retiredEngines_;
    std::vector<RetiredPtr<BiquadChain>> retiredEQs_;

    // Wait-free raw pointers + odd/even callback sequence counter for RT audio thread.
    std::atomic<NUOLSEngine*> rtEngine_{nullptr};
    std::atomic<BiquadChain*> rtEQ_{nullptr};
    std::atomic<uint64_t>     callbackSeq_{0};

    std::atomic<bool> stereoEqMode_{false};
    std::atomic<float> stereoGain_{1.0f};  // master gain for stereo EQ mode; the engine has its own
    std::atomic<bool> swapLR_{false};
    std::atomic<bool> manualLoopbackBlocked_{false};
    std::atomic<bool> deviceLoopbackBlocked_{false};
    bool              hasConfiguredDeviceNames_ = false;
    juce::String      configuredInName_;
    juce::String      configuredOutName_;
    std::atomic<double> currentSampleRate_{48000.0};
    std::shared_ptr<std::atomic<bool>> aliveFlag_;

    OutputLimiter limiter_;

    // Per-callback scratch buffers: never allocated on audio thread.
    std::array<float, MAX_BUFFER_FRAMES * 2> interleavedOut_{};
    std::array<float, MAX_BUFFER_FRAMES>     waveMonoBuf_{};
    std::array<const float*, MAX_CHANNELS>   chunkInPtrs_{};

    Metrics metrics_;

    void pruneRetiredLocked();
    float computePeak(const float* buf, int numSamples) const noexcept;
};

} // namespace hearGOD
