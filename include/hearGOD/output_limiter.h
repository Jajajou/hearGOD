#pragma once
#include <cstdint>

namespace hearGOD {

// Implemented in output_limiter.cpp compiled with -fno-fast-math so
// -ffinite-math-only cannot optimize away IEEE-754 NaN/Inf bit checks.
bool isNonFiniteBits(float x) noexcept;
float sanitizeSample(float x) noexcept;

// RT-safe stereo-linked peak limiter (<= 0 dBFS) with IEEE-754 NaN/Inf sanitizer.
// Unity gain for signals at or below ceiling; instant attack + smooth release
// plus hard safety clamp at [-ceiling, +ceiling].
class OutputLimiter {
public:
    explicit OutputLimiter(double sampleRate = 48000.0,
                           float ceiling = 1.0f,
                           float releaseMs = 50.0f) noexcept;

    void prepare(double sampleRate) noexcept;
    void reset() noexcept;

    void processStereoInterleaved(float* data, int numFrames) noexcept;
    void processStereoPlanar(float* left, float* right, int numFrames) noexcept;

    float currentGain() const noexcept { return gain_; }
    float ceiling() const noexcept { return ceiling_; }

private:
    float ceiling_      = 1.0f;
    float releaseMs_    = 50.0f;
    float releaseAlpha_ = 0.0004f;
    float gain_         = 1.0f;

    void processSamplePair(float& l, float& r) noexcept;
    float clampCeiling(float x) const noexcept;
};

} // namespace hearGOD
