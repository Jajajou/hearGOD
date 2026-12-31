#pragma once
#include "hearGOD/biquad_chain.h"
#include "hearGOD/peq_parser.h"
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace hearGOD {

struct FRPoint {
    float freqHz = 0.0f;
    float db     = 0.0f;
};

using FRCurve = std::vector<std::pair<float, float>>;

// Parse frequency-response CSV/TXT text (supports comma, comma+space, tab, whitespace).
FRCurve parseFRText(std::string_view text);

struct AutoEQOptions {
    int   maxFilters      = 10;
    float sampleRate      = 48000.0f;
    float minFreq         = 20.0f;
    float maxFreq         = 16000.0f;
    float minQ            = 0.4f;
    float maxQ            = 3.8f;
    float maxGainDb       = 12.0f;
    bool  smoothCurves    = true;
    bool  tameHighTreble  = true;
    float maxHighBoostDb  = 5.0f;
    float maxHighQ        = 2.5f;
    float minFilterGainDb = 0.35f;
    std::string measurementRig; // e.g. "IEC60318-4", "GRAS RA0045", "Bruel & Kjaer 5128"
};

// Steady-state magnitude response (dB) of a single biquad at freqHz.
float biquadMagnitudeDb(const BiquadCoeff& c, float freqHz, float sr) noexcept;

// Combined steady-state magnitude response (dB) of a PEQPreset (including preampDb).
float presetMagnitudeDb(const PEQPreset& preset, float freqHz, float sr) noexcept;

// Fit a parametric EQ preset (up to opts.maxFilters biquads) matching rawFR to target,
// normalized in the 300-3000 Hz band and scaled via preampDb so peak gain across
// 20-20000 Hz never exceeds 0.0 dB.
PEQPreset optimizePEQ(const FRCurve& rawFR, const FRCurve& target,
                      const AutoEQOptions& opts = {});

// Format a PEQPreset as Equalizer APO ParametricEQ text (round-trips through parsePEQ).
std::string formatPEQ(const PEQPreset& preset, const std::string& comment = {});

// Mid-band (200-4000 Hz log-frequency weighted) loudness offset in dB:
// adding this gain to candidate's preampDb matches ref's perceived loudness.
float computeLoudnessMatchGainDb(const PEQPreset& ref, const PEQPreset& candidate,
                                 float sampleRate = 48000.0f) noexcept;

} // namespace hearGOD
