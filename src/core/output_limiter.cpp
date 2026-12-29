#include "hearGOD/output_limiter.h"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace hearGOD {

bool isNonFiniteBits(float x) noexcept
{
    uint32_t bits = 0;
    std::memcpy(&bits, &x, sizeof(bits));
    return (bits & 0x7F800000u) == 0x7F800000u;
}

float sanitizeSample(float x) noexcept
{
    return isNonFiniteBits(x) ? 0.0f : x;
}

OutputLimiter::OutputLimiter(double sampleRate, float ceiling, float releaseMs) noexcept
    : ceiling_(ceiling > 0.0f ? ceiling : 1.0f)
    , releaseMs_(releaseMs > 0.1f ? releaseMs : 0.1f)
{
    prepare(sampleRate);
}

void OutputLimiter::prepare(double sampleRate) noexcept
{
    const double sr = (sampleRate >= 8000.0) ? sampleRate : 48000.0;
    const double releaseSamples = (static_cast<double>(releaseMs_) * 0.001) * sr;
    releaseAlpha_ = static_cast<float>(1.0 - std::exp(-1.0 / releaseSamples));
}

void OutputLimiter::reset() noexcept
{
    gain_ = 1.0f;
}

float OutputLimiter::clampCeiling(float x) const noexcept
{
    const float s = sanitizeSample(x);
    if (s > ceiling_)  return ceiling_;
    if (s < -ceiling_) return -ceiling_;
    return s;
}

void OutputLimiter::processSamplePair(float& l, float& r) noexcept
{
    const float cleanL = sanitizeSample(l);
    const float cleanR = sanitizeSample(r);

    const float peak = std::max(std::fabs(cleanL), std::fabs(cleanR));
    const float targetGain = (peak > ceiling_) ? (ceiling_ / peak) : 1.0f;

    if (targetGain < gain_) {
        gain_ = targetGain;
    } else {
        gain_ += releaseAlpha_ * (targetGain - gain_);
        if (gain_ > 1.0f) gain_ = 1.0f;
    }

    l = clampCeiling(cleanL * gain_);
    r = clampCeiling(cleanR * gain_);
}

void OutputLimiter::processStereoInterleaved(float* data, int numFrames) noexcept
{
    if (!data || numFrames <= 0) return;
    for (int f = 0; f < numFrames; ++f)
        processSamplePair(data[2 * f], data[2 * f + 1]);
}

void OutputLimiter::processStereoPlanar(float* left, float* right, int numFrames) noexcept
{
    if (!left || !right || numFrames <= 0) return;
    for (int f = 0; f < numFrames; ++f)
        processSamplePair(left[f], right[f]);
}

} // namespace hearGOD
