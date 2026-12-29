#pragma once

#include "hearGOD/types.h"
#include <cmath>
#include <numbers>

namespace hearGOD {

struct RadarPoint {
    float x = 0.0f;
    float y = 0.0f;
    bool  isHeight = false;
    bool  isLFE    = false;
};

// Project a speaker's SOFA azimuth/elevation onto a top-down 2D head radar.
// Convention: azimuth 0° = top (front), +90° = left, -90° = right, ±180° = bottom.
inline RadarPoint projectSpeakerToRadar(const SpeakerInfo& info,
                                        float cx, float cy,
                                        float earRadius, float topRadius) noexcept
{
    if (info.isLFE)
        return { cx, cy + topRadius * 0.52f, false, true };

    const bool isHeight = std::abs(info.position.elevation) > 5.0f;
    const float r = isHeight ? topRadius : earRadius;
    constexpr float kDegToRad = std::numbers::pi_v<float> / 180.0f;
    const float rad = -info.position.azimuth * kDegToRad;

    return {
        cx + r * std::sin(rad),
        cy - r * std::cos(rad),
        isHeight,
        false
    };
}

} // namespace hearGOD
