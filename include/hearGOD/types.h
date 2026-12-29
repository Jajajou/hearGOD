#pragma once
#include <cstdint>
#include <array>
#include <string>
#include <string_view>

namespace hearGOD {

constexpr int BUFFER_FRAMES     = 256;      // default 5.33ms latency
constexpr int MAX_BUFFER_FRAMES = 1024;     // stack limit for RT arrays
constexpr int MAX_CHANNELS      = 16;       // BlackHole 16ch

// Canonical Dolby Atmos 9.1.6 speaker channel IDs.
// Numeric values 0..15 match SPEAKER_TABLE indices and Atmos 9.1.6 slot order.
enum class Channel : uint8_t {
    FL  = 0,  // Front Left          (CoreAudio L)
    FR  = 1,  // Front Right         (CoreAudio R)
    FC  = 2,  // Front Center        (CoreAudio C)
    LFE = 3,  // Low Frequency Effects
    SL  = 4,  // Side Left           (CoreAudio Ls)
    SR  = 5,  // Side Right          (CoreAudio Rs)
    BL  = 6,  // Back Left           (CoreAudio Rls)
    BR  = 7,  // Back Right          (CoreAudio Rrs)
    LW  = 8,  // Left Wide           (CoreAudio Lw)
    RW  = 9,  // Right Wide          (CoreAudio Rw)
    TFL = 10, // Top Front Left      (CoreAudio Vhl)
    TFR = 11, // Top Front Right     (CoreAudio Vhr)
    TSL = 12, // Top Side Left       (CoreAudio Ltm)
    TSR = 13, // Top Side Right      (CoreAudio Rtm)
    TBL = 14, // Top Back Left       (CoreAudio Ltr)
    TBR = 15, // Top Back Right      (CoreAudio Rtr)
    INVALID = 255
};

// SOFA azimuth/elevation for each channel (degrees)
// Convention: azimuth 0° = front, +90° = left, -90° = right, elevation 0° = horizontal, +90° = up
struct SpeakerPosition {
    float azimuth;    // degrees
    float elevation;  // degrees
    float distance;   // meters (usually 1.0 for HRTF)
};

// Single canonical metadata entry for one speaker channel.
struct SpeakerInfo {
    Channel         channel;
    const char*     tag;
    const char*     name;
    SpeakerPosition position;
    bool            isLFE;
};

// Single source of truth for all 16 speaker channels, indexed by static_cast<int>(Channel).
inline constexpr std::array<SpeakerInfo, MAX_CHANNELS> SPEAKER_TABLE = {{
    { Channel::FL,  "FL",  "Front Left",       {  30.0f,  0.0f, 1.0f }, false },
    { Channel::FR,  "FR",  "Front Right",      { -30.0f,  0.0f, 1.0f }, false },
    { Channel::FC,  "FC",  "Front Center",     {   0.0f,  0.0f, 1.0f }, false },
    { Channel::LFE, "LFE", "Low Freq Effects", {   0.0f,  0.0f, 1.0f }, true  },
    { Channel::SL,  "SL",  "Side Left",        {  90.0f,  0.0f, 1.0f }, false },
    { Channel::SR,  "SR",  "Side Right",       { -90.0f,  0.0f, 1.0f }, false },
    { Channel::BL,  "BL",  "Back Left",        { 135.0f,  0.0f, 1.0f }, false },
    { Channel::BR,  "BR",  "Back Right",       {-135.0f,  0.0f, 1.0f }, false },
    { Channel::LW,  "LW",  "Left Wide",        {  60.0f,  0.0f, 1.0f }, false },
    { Channel::RW,  "RW",  "Right Wide",       { -60.0f,  0.0f, 1.0f }, false },
    { Channel::TFL, "TFL", "Top Front Left",   {  45.0f, 45.0f, 1.0f }, false },
    { Channel::TFR, "TFR", "Top Front Right",  { -45.0f, 45.0f, 1.0f }, false },
    { Channel::TSL, "TSL", "Top Side Left",    {  90.0f, 45.0f, 1.0f }, false },
    { Channel::TSR, "TSR", "Top Side Right",   { -90.0f, 45.0f, 1.0f }, false },
    { Channel::TBL, "TBL", "Top Back Left",    { 135.0f, 45.0f, 1.0f }, false },
    { Channel::TBR, "TBR", "Top Back Right",   {-135.0f, 45.0f, 1.0f }, false },
}};

inline constexpr SpeakerInfo INVALID_SPEAKER_INFO {
    Channel::INVALID, "INVALID", "Invalid", { 0.0f, 0.0f, 1.0f }, false
};

inline constexpr const SpeakerInfo& speakerInfo(Channel ch) noexcept
{
    const auto idx = static_cast<uint8_t>(ch);
    if (idx < MAX_CHANNELS)
        return SPEAKER_TABLE[idx];
    return INVALID_SPEAKER_INFO;
}

inline constexpr const char* channelName(Channel ch) noexcept
{
    return speakerInfo(ch).tag;
}

namespace detail {
inline constexpr std::array<SpeakerPosition, MAX_CHANNELS> buildSpeakerPositions() noexcept
{
    std::array<SpeakerPosition, MAX_CHANNELS> out{};
    for (size_t i = 0; i < static_cast<size_t>(MAX_CHANNELS); ++i)
        out[i] = SPEAKER_TABLE[i].position;
    return out;
}
} // namespace detail

// Backwards-compatible position arrays derived from SPEAKER_TABLE (indexed by Channel enum value)
inline constexpr std::array<SpeakerPosition, MAX_CHANNELS> SPEAKER_POSITIONS_7_1_4 =
    detail::buildSpeakerPositions();
inline constexpr auto& SPEAKER_POSITIONS_7_1 = SPEAKER_POSITIONS_7_1_4;

// Input slot index (0..15) → logical speaker Channel
using ChannelMap = std::array<Channel, MAX_CHANNELS>;

// Canonical macOS kAudioChannelLayoutTag_Atmos_9_1_6 slot order:
// L(1), R(2), C(3), LFE(4), Ls(5), Rs(6), Rls(33), Rrs(34),
// Lw(35), Rw(36), Vhl(13), Vhr(15), Ltm(49), Rtm(51), Ltr(52), Rtr(54)
inline constexpr ChannelMap defaultAtmos916Layout() noexcept
{
    return {{
        Channel::FL,  Channel::FR,  Channel::FC,  Channel::LFE,
        Channel::SL,  Channel::SR,  Channel::BL,  Channel::BR,
        Channel::LW,  Channel::RW,  Channel::TFL, Channel::TFR,
        Channel::TSL, Channel::TSR, Channel::TBL, Channel::TBR,
    }};
}

inline constexpr const char* layoutLabel(int numChannels, bool stereoMode = false) noexcept
{
    if (stereoMode || numChannels <= 2) return "2.0";
    if (numChannels >= 16) return "9.1.6";
    if (numChannels >= 12) return "7.1.4";
    if (numChannels >= 8)  return "7.1";
    if (numChannels >= 6)  return "5.1";
    return "2.0";
}

struct AudioConfig {
    int inputDevice  = -1;   // PortAudio device index (-1 = default)
    int outputDevice = -1;
    int inputChannels  = 16;  // 9.1.6 Atmos bed default (Apple Music / Dolby 16ch)
    int outputChannels = 2;
    float masterGainDb = -9.5f;
    float lfeGainDb    = 0.0f;
    bool  keepAlive    = false;  // send silent stream to keep DAC awake
    bool  swapLR       = false;  // swap L/R output (for reversed IEM wear)
    bool  stereoEqMode = false;  // bypass binaural engine — stereo passthrough + EQ only
    int   bufferFrames = BUFFER_FRAMES;  // PortAudio buffer size (tweak to reduce xruns)
    std::string sofaPath;    // path to .sofa HRIR file
    std::string eqPath;      // path to APO ParametricEQ .txt (empty = no EQ)
};

// Returns true when both device names are non-empty and refer to the same device.
inline bool isSameAudioDeviceName(std::string_view inName, std::string_view outName) noexcept
{
    auto trim = [](std::string_view sv) noexcept {
        while (!sv.empty() && (sv.front() == ' ' || sv.front() == '\t')) sv.remove_prefix(1);
        while (!sv.empty() && (sv.back()  == ' ' || sv.back()  == '\t')) sv.remove_suffix(1);
        return sv;
    };
    const auto a = trim(inName);
    const auto b = trim(outName);
    return !a.empty() && !b.empty() && a == b;
}

} // namespace hearGOD
