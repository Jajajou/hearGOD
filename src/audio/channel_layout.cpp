#include "hearGOD/channel_layout.h"

#include <AudioToolbox/AudioToolbox.h>
#include <CoreAudio/CoreAudio.h>
#include <CoreFoundation/CoreFoundation.h>
#include <algorithm>
#include <cstddef>
#include <cstring>
#include <vector>

namespace hearGOD {

Channel channelFromCoreAudioLabel(uint32_t label) noexcept
{
    switch (label) {
        case kAudioChannelLabel_Left:                 return Channel::FL;   // 1
        case kAudioChannelLabel_Right:                return Channel::FR;   // 2
        case kAudioChannelLabel_Center:               return Channel::FC;   // 3
        case kAudioChannelLabel_LFEScreen:            return Channel::LFE;  // 4
        case kAudioChannelLabel_LeftSurround:         return Channel::SL;   // 5 (Ls)
        case kAudioChannelLabel_RightSurround:        return Channel::SR;   // 6 (Rs)
        case kAudioChannelLabel_RearSurroundLeft:     return Channel::BL;   // 33 (Rls)
        case kAudioChannelLabel_RearSurroundRight:    return Channel::BR;   // 34 (Rrs)
        case kAudioChannelLabel_LeftWide:             return Channel::LW;   // 35 (Lw)
        case kAudioChannelLabel_RightWide:            return Channel::RW;   // 36 (Rw)
        case kAudioChannelLabel_VerticalHeightLeft:   return Channel::TFL;  // 13 (Vhl / LeftTopFront)
        case kAudioChannelLabel_VerticalHeightRight:  return Channel::TFR;  // 15 (Vhr / RightTopFront)
        case kAudioChannelLabel_LeftTopMiddle:        return Channel::TSL;  // 49 (Ltm)
        case kAudioChannelLabel_RightTopMiddle:       return Channel::TSR;  // 51 (Rtm)
        case kAudioChannelLabel_LeftTopRear:          return Channel::TBL;  // 52 (Ltr)
        case kAudioChannelLabel_RightTopRear:         return Channel::TBR;  // 54 (Rtr)
        // Common aliases in WAVE/MPEG layouts
        case kAudioChannelLabel_TopBackLeft:          return Channel::TBL;  // 16
        case kAudioChannelLabel_TopBackRight:         return Channel::TBR;  // 18
        case kAudioChannelLabel_LeftSideSurround:     return Channel::SL;   // 55
        case kAudioChannelLabel_RightSideSurround:    return Channel::SR;   // 56
        case kAudioChannelLabel_LeftBackSurround:     return Channel::BL;   // 63
        case kAudioChannelLabel_RightBackSurround:    return Channel::BR;   // 64
        default:                                      return Channel::INVALID;
    }
}

ChannelLayoutInfo mapCoreAudioLabels(const uint32_t* labels, int count) noexcept
{
    ChannelLayoutInfo info;
    if (!labels || count <= 0)
        return info; // default Atmos 9.1.6 fallback, fromDevice = false

    const int n = std::min(count, MAX_CHANNELS);

    // Virtual loopback drivers (e.g. BlackHole 16ch) report sequential 1..N channel numbers
    // on ScopeInput when the real speaker layout is only configured on ScopeOutput.
    if (n > 6) {
        bool isSequential = true;
        for (int i = 0; i < n; ++i) {
            if (labels[i] != static_cast<uint32_t>(i + 1)) {
                isSequential = false;
                break;
            }
        }
        if (isSequential)
            return info;
    }

    ChannelMap mapped;
    mapped.fill(Channel::INVALID);

    int validCount = 0;
    for (int i = 0; i < n; ++i) {
        Channel ch = channelFromCoreAudioLabel(labels[i]);
        mapped[i] = ch;
        if (ch != Channel::INVALID)
            ++validCount;
    }

    if (validCount == 0)
        return info; // unsupported/unmapped labels -> fallback to Atmos 9.1.6

    info.map = mapped;
    info.activeChannels = n;
    info.fromDevice = true;
    return info;
}

namespace {

ChannelLayoutInfo extractFromAudioChannelLayout(const AudioChannelLayout* layout,
                                                size_t byteSize)
{
    ChannelLayoutInfo fallback;
    if (!layout || byteSize < offsetof(AudioChannelLayout, mChannelDescriptions))
        return fallback;

    const AudioChannelLayoutTag tag = layout->mChannelLayoutTag;

    if (tag == kAudioChannelLayoutTag_UseChannelDescriptions) {
        const UInt32 descCount = layout->mNumberChannelDescriptions;
        const size_t required = offsetof(AudioChannelLayout, mChannelDescriptions)
                              + static_cast<size_t>(descCount) * sizeof(AudioChannelDescription);
        if (descCount == 0 || required > byteSize)
            return fallback;

        std::vector<uint32_t> labels;
        labels.reserve(descCount);
        for (UInt32 i = 0; i < descCount; ++i)
            labels.push_back(static_cast<uint32_t>(layout->mChannelDescriptions[i].mChannelLabel));
        return mapCoreAudioLabels(labels.data(), static_cast<int>(labels.size()));
    }

    if (tag == kAudioChannelLayoutTag_UseChannelBitmap) {
        UInt32 bitmap = layout->mChannelBitmap;
        UInt32 expandedSize = 0;
        if (AudioFormatGetPropertyInfo(kAudioFormatProperty_ChannelLayoutForBitmap,
                                       sizeof(bitmap), &bitmap, &expandedSize) == noErr
            && expandedSize >= sizeof(AudioChannelLayout)) {
            std::vector<uint8_t> buf(expandedSize);
            auto* expanded = reinterpret_cast<AudioChannelLayout*>(buf.data());
            if (AudioFormatGetProperty(kAudioFormatProperty_ChannelLayoutForBitmap,
                                       sizeof(bitmap), &bitmap, &expandedSize, expanded) == noErr
                && expanded->mChannelLayoutTag == kAudioChannelLayoutTag_UseChannelDescriptions) {
                return extractFromAudioChannelLayout(expanded, expandedSize);
            }
        }
        return fallback;
    }

    // Named AudioChannelLayoutTag (e.g. kAudioChannelLayoutTag_Atmos_9_1_6)
    UInt32 expandedSize = 0;
    if (AudioFormatGetPropertyInfo(kAudioFormatProperty_ChannelLayoutForTag,
                                   sizeof(tag), &tag, &expandedSize) == noErr
        && expandedSize >= sizeof(AudioChannelLayout)) {
        std::vector<uint8_t> buf(expandedSize);
        auto* expanded = reinterpret_cast<AudioChannelLayout*>(buf.data());
        if (AudioFormatGetProperty(kAudioFormatProperty_ChannelLayoutForTag,
                                   sizeof(tag), &tag, &expandedSize, expanded) == noErr
            && expanded->mChannelLayoutTag == kAudioChannelLayoutTag_UseChannelDescriptions) {
            return extractFromAudioChannelLayout(expanded, expandedSize);
        }
    }

    if (tag == kAudioChannelLayoutTag_Atmos_9_1_6) {
        fallback.fromDevice = true;
        return fallback;
    }

    return fallback;
}

bool deviceHasInput(AudioDeviceID id)
{
    AudioObjectPropertyAddress addr {
        kAudioDevicePropertyStreamConfiguration,
        kAudioDevicePropertyScopeInput,
        kAudioObjectPropertyElementMain
    };
    UInt32 size = 0;
    if (AudioObjectGetPropertyDataSize(id, &addr, 0, nullptr, &size) != noErr || size == 0)
        return false;

    std::vector<uint8_t> buf(size);
    auto* abl = reinterpret_cast<AudioBufferList*>(buf.data());
    if (AudioObjectGetPropertyData(id, &addr, 0, nullptr, &size, abl) != noErr)
        return false;

    for (UInt32 i = 0; i < abl->mNumberBuffers; ++i) {
        if (abl->mBuffers[i].mNumberChannels > 0)
            return true;
    }
    return false;
}

std::string getDeviceName(AudioDeviceID id)
{
    CFStringRef cfName = nullptr;
    UInt32 size = sizeof(cfName);
    AudioObjectPropertyAddress addr {
        kAudioDevicePropertyDeviceNameCFString,
        kAudioObjectPropertyScopeGlobal,
        kAudioObjectPropertyElementMain
    };
    if (AudioObjectGetPropertyData(id, &addr, 0, nullptr, &size, &cfName) != noErr || !cfName)
        return {};

    char buf[512] = {};
    const bool ok = CFStringGetCString(cfName, buf, sizeof(buf), kCFStringEncodingUTF8);
    CFRelease(cfName);
    return ok ? std::string(buf) : std::string{};
}

AudioDeviceID findInputDeviceByName(const std::string& deviceName)
{
    if (deviceName.empty()) {
        AudioDeviceID defId = kAudioObjectUnknown;
        UInt32 size = sizeof(defId);
        AudioObjectPropertyAddress addr {
            kAudioHardwarePropertyDefaultInputDevice,
            kAudioObjectPropertyScopeGlobal,
            kAudioObjectPropertyElementMain
        };
        if (AudioObjectGetPropertyData(kAudioObjectSystemObject, &addr, 0, nullptr,
                                       &size, &defId) == noErr)
            return defId;
        return kAudioObjectUnknown;
    }

    AudioObjectPropertyAddress addr {
        kAudioHardwarePropertyDevices,
        kAudioObjectPropertyScopeGlobal,
        kAudioObjectPropertyElementMain
    };
    UInt32 size = 0;
    if (AudioObjectGetPropertyDataSize(kAudioObjectSystemObject, &addr, 0, nullptr, &size) != noErr
        || size == 0)
        return kAudioObjectUnknown;

    std::vector<AudioDeviceID> devices(size / sizeof(AudioDeviceID));
    if (AudioObjectGetPropertyData(kAudioObjectSystemObject, &addr, 0, nullptr,
                                   &size, devices.data()) != noErr)
        return kAudioObjectUnknown;

    for (AudioDeviceID id : devices) {
        if (!deviceHasInput(id)) continue;
        if (getDeviceName(id) == deviceName)
            return id;
    }
    return kAudioObjectUnknown;
}

} // namespace

ChannelLayoutInfo readDeviceChannelLayoutForScope(uint32_t audioDeviceID,
                                                   AudioObjectPropertyScope scope)
{
    ChannelLayoutInfo fallback;
    if (audioDeviceID == kAudioObjectUnknown)
        return fallback;

    AudioObjectPropertyAddress addr {
        kAudioDevicePropertyPreferredChannelLayout,
        scope,
        kAudioObjectPropertyElementMain
    };
    UInt32 size = 0;
    if (AudioObjectGetPropertyDataSize(static_cast<AudioDeviceID>(audioDeviceID),
                                       &addr, 0, nullptr, &size) != noErr
        || size < sizeof(AudioChannelLayout))
        return fallback;

    std::vector<uint8_t> buf(size);
    if (AudioObjectGetPropertyData(static_cast<AudioDeviceID>(audioDeviceID),
                                   &addr, 0, nullptr, &size, buf.data()) != noErr)
        return fallback;

    const auto* layout = reinterpret_cast<const AudioChannelLayout*>(buf.data());
    return extractFromAudioChannelLayout(layout, size);
}

ChannelLayoutInfo readDeviceChannelLayout(uint32_t audioDeviceID)
{
    ChannelLayoutInfo inInfo = readDeviceChannelLayoutForScope(
        audioDeviceID, kAudioDevicePropertyScopeInput);
    if (inInfo.fromDevice)
        return inInfo;

    // Loopback virtual devices (e.g. BlackHole 16ch) expose the OS Atmos speaker layout
    // on ScopeOutput while ScopeInput holds unmapped 1..N channel numbers.
    ChannelLayoutInfo outInfo = readDeviceChannelLayoutForScope(
        audioDeviceID, kAudioDevicePropertyScopeOutput);
    if (outInfo.fromDevice)
        return outInfo;

    return inInfo;
}

ChannelLayoutInfo readInputChannelLayout(const std::string& deviceName)
{
    const AudioDeviceID id = findInputDeviceByName(deviceName);
    return readDeviceChannelLayout(static_cast<uint32_t>(id));
}

} // namespace hearGOD
