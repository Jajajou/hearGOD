#pragma once
#include "hearGOD/nuols_engine.h"
#include "hearGOD/biquad_chain.h"
#include "hearGOD/types.h"
#include <portaudio.h>
#include <memory>
#include <atomic>

namespace hearGOD {

class PortAudioBackend {
public:
    PortAudioBackend(AudioConfig config,
                     std::shared_ptr<NUOLSEngine> engine,
                     std::shared_ptr<BiquadChain> eq);
    ~PortAudioBackend();

    // Probe device SR without opening a stream. Returns 48000 on failure.
    static int probeDeviceSampleRate(const AudioConfig& cfg);
    // Probe input device name without opening a stream. Returns empty string on failure.
    static std::string probeInputDeviceName(const AudioConfig& cfg);

    bool start();
    void stop();
    bool isRunning() const { return running_.load(); }
    int deviceSampleRate() const { return deviceSampleRate_; }

    // List available devices to stdout
    static void listDevices();

    // True when inDevice and outDevice refer to the same valid PortAudio device.
    static bool isLoopbackDevicePair(int inDevice, int outDevice) noexcept
    {
        return inDevice >= 0 && inDevice == outDevice;
    }

    // Statistics (updated each callback)
    struct Stats {
        std::atomic<int> xrunCount{0};
        std::atomic<double> cpuLoad{0.0};
    };
    const Stats& stats() const { return stats_; }

private:
    AudioConfig config_;
    std::shared_ptr<NUOLSEngine> engine_;
    std::shared_ptr<BiquadChain> eq_;
    PaStream* stream_          = nullptr;
    PaStream* keepAliveStream_ = nullptr;
    std::atomic<bool> running_{false};
    int deviceSampleRate_      = 48000;
    Stats stats_;
    void* callbackUserData_ = nullptr;  // owned, freed in stop()

    bool startKeepAlive();
    void stopKeepAlive();

    static int paCallback(const void* inputBuffer,
                          void* outputBuffer,
                          unsigned long framesPerBuffer,
                          const PaStreamCallbackTimeInfo* timeInfo,
                          PaStreamCallbackFlags statusFlags,
                          void* userData);

    static int keepAliveCallback(const void* inputBuffer,
                                 void* outputBuffer,
                                 unsigned long framesPerBuffer,
                                 const PaStreamCallbackTimeInfo* timeInfo,
                                 PaStreamCallbackFlags statusFlags,
                                 void* userData);

};

} // namespace hearGOD
