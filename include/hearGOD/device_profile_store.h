#pragma once
#include <map>
#include <string>
#include <vector>

namespace hearGOD {

// Pure, unit-testable store for per-output-device EQ associations,
// 3.5 mm headphone jack profile history, and system output auto-switch state.
class DeviceProfileStore
{
public:
    struct JackProfile {
        std::string name;
        std::string path;
    };

    // Remember an EQ preset path for a given output device name.
    // Empty eqPath clears the mapping for that device.
    void setDeviceEQ(const std::string& deviceName, const std::string& eqPath);

    // Return remembered EQ preset path for output device, or empty string if none.
    std::string eqForDevice(const std::string& deviceName) const;

    const std::map<std::string, std::string>& deviceEQMap() const noexcept
    {
        return deviceEqMap_;
    }

    // Returns true when deviceName refers to macOS 3.5 mm "External Headphones".
    static bool isExternalHeadphones(const std::string& deviceName);

    // Record a headphone EQ profile used on the 3.5 mm jack (deduplicated by path).
    void recordJackProfile(const std::string& name, const std::string& path);

    // Remove a jack profile by path (e.g. when user deletes an EQ profile).
    void removeJackProfile(const std::string& path);

    // Returns true when deviceName is External Headphones and >= 2 profiles are known.
    bool needsJackPrompt(const std::string& deviceName) const;

    const std::vector<JackProfile>& jackHeadphoneProfiles() const noexcept
    {
        return jackHeadphoneProfiles_;
    }

    // System output auto-switch helpers.
    static bool isBlackHoleDevice(const std::string& deviceName);
    static bool shouldSavePreviousOutput(const std::string& currentDefault);
    static bool shouldRestoreOnQuit(const std::string& currentDefault,
                                    const std::string& savedPrevious);

    void setSavedPreviousOutput(const std::string& deviceName);
    const std::string& savedPreviousOutput() const noexcept
    {
        return savedPreviousOutput_;
    }

    void clear();

private:
    std::map<std::string, std::string> deviceEqMap_;
    std::vector<JackProfile>           jackHeadphoneProfiles_;
    std::string                        savedPreviousOutput_;
};

} // namespace hearGOD
