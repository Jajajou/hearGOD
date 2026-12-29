#pragma once

#include <cmath>

namespace hearGOD {

struct MeterChannelState {
    float display   = 0.0f;
    float hold      = 0.0f;
    int   holdCount = 0;
};

// 30 Hz equivalents of the original 50 Hz ballistics (0.90^50 ≈ 0.839^30, 40*30/50 = 24).
inline constexpr int   kMeterHoldFrames30Hz = 24;
inline constexpr float kMeterDecay30Hz      = 0.839f;
inline constexpr float kMeterNoiseFloor     = 0.0001f; // -80 dBFS ("-inf" threshold)

// Advance one meter channel by one frame. Returns true if visible display or hold changed.
inline bool updateMeterChannel(MeterChannelState& ch,
                               float incoming,
                               float decayPerFrame = kMeterDecay30Hz,
                               int holdFrames      = kMeterHoldFrames30Hz,
                               float noiseFloor    = kMeterNoiseFloor) noexcept
{
    const float prevDisplay = ch.display;
    const float prevHold    = ch.hold;

    const float effective = (incoming >= noiseFloor) ? incoming : 0.0f;

    if (effective >= ch.display) {
        ch.display = effective;
    } else {
        ch.display *= decayPerFrame;
        if (ch.display < noiseFloor)
            ch.display = 0.0f;
    }

    if (effective >= ch.hold) {
        ch.hold = effective;
        ch.holdCount = holdFrames;
    } else if (ch.holdCount > 0) {
        --ch.holdCount;
    } else {
        ch.hold *= decayPerFrame;
        if (ch.hold < noiseFloor)
            ch.hold = 0.0f;
    }

    constexpr float kVisibleEps = 1e-5f;
    const bool displayChanged =
        (std::abs(ch.display - prevDisplay) > kVisibleEps) ||
        ((ch.display == 0.0f) != (prevDisplay == 0.0f));
    const bool holdChanged =
        (std::abs(ch.hold - prevHold) > kVisibleEps) ||
        ((ch.hold == 0.0f) != (prevHold == 0.0f));

    return displayChanged || holdChanged;
}

} // namespace hearGOD
