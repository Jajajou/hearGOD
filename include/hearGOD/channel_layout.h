#pragma once
#include "hearGOD/types.h"
#include <cstdint>
#include <string>

namespace hearGOD {

struct ChannelLayoutInfo {
    ChannelMap map = defaultAtmos916Layout();
    int activeChannels = MAX_CHANNELS;
    bool fromDevice = false;  // true if read from CoreAudio device, false if fallback
};

// Pure CoreAudio AudioChannelLabel -> Channel mapper.
// Handles Atmos 9.1.6 labels [1,2,3,4,5,6,33,34,35,36,13,15,49,51,52,54]
// as well as common WAVE/MPEG surround & height aliases.
Channel channelFromCoreAudioLabel(uint32_t label) noexcept;

// Map a raw array of CoreAudio AudioChannelLabel values into a ChannelLayoutInfo.
// Falls back to defaultAtmos916Layout() (fromDevice = false) when null, empty,
// or when no labels map to a known speaker Channel.
ChannelLayoutInfo mapCoreAudioLabels(const uint32_t* labels, int count) noexcept;

// Query CoreAudio kAudioDevicePropertyPreferredChannelLayout for a specific
// AudioDeviceID (input scope). Falls back to Atmos 9.1.6 when unavailable or unsupported.
ChannelLayoutInfo readDeviceChannelLayout(uint32_t audioDeviceID);

// Query the input channel layout by CoreAudio device name.
// If deviceName is empty, uses kAudioHardwarePropertyDefaultInputDevice.
// Falls back to Atmos 9.1.6 when unavailable or unsupported.
ChannelLayoutInfo readInputChannelLayout(const std::string& deviceName);

} // namespace hearGOD
