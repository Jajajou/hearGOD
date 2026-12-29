#include "hearGOD/device_profile_store.h"
#include <algorithm>
#include <filesystem>

namespace hearGOD {

void DeviceProfileStore::setDeviceEQ(const std::string& deviceName, const std::string& eqPath)
{
    if (deviceName.empty())
        return;

    if (eqPath.empty()) {
        deviceEqMap_.erase(deviceName);
        return;
    }

    deviceEqMap_[deviceName] = eqPath;
}

std::string DeviceProfileStore::eqForDevice(const std::string& deviceName) const
{
    const auto it = deviceEqMap_.find(deviceName);
    if (it == deviceEqMap_.end())
        return {};
    return it->second;
}

bool DeviceProfileStore::isExternalHeadphones(const std::string& deviceName)
{
    return deviceName.rfind("External Headphones", 0) == 0;
}

void DeviceProfileStore::recordJackProfile(const std::string& name, const std::string& path)
{
    if (path.empty())
        return;

    std::string resolvedName = name;
    if (resolvedName.empty()) {
        resolvedName = std::filesystem::path(path).stem().string();
        if (resolvedName.empty())
            resolvedName = path;
    }

    for (auto& existing : jackHeadphoneProfiles_) {
        if (existing.path == path) {
            existing.name = resolvedName;
            return;
        }
    }

    jackHeadphoneProfiles_.push_back({ resolvedName, path });
}

void DeviceProfileStore::removeJackProfile(const std::string& path)
{
    jackHeadphoneProfiles_.erase(
        std::remove_if(jackHeadphoneProfiles_.begin(),
                       jackHeadphoneProfiles_.end(),
                       [&](const JackProfile& jp) { return jp.path == path; }),
        jackHeadphoneProfiles_.end());
}

bool DeviceProfileStore::needsJackPrompt(const std::string& deviceName) const
{
    return isExternalHeadphones(deviceName) && jackHeadphoneProfiles_.size() >= 2;
}

bool DeviceProfileStore::isBlackHoleDevice(const std::string& deviceName)
{
    return deviceName.rfind("BlackHole", 0) == 0;
}

bool DeviceProfileStore::shouldSavePreviousOutput(const std::string& currentDefault)
{
    return !currentDefault.empty() && !isBlackHoleDevice(currentDefault);
}

bool DeviceProfileStore::shouldRestoreOnQuit(const std::string& currentDefault,
                                             const std::string& savedPrevious)
{
    return !savedPrevious.empty()
        && !isBlackHoleDevice(savedPrevious)
        && isBlackHoleDevice(currentDefault);
}

void DeviceProfileStore::setSavedPreviousOutput(const std::string& deviceName)
{
    savedPreviousOutput_ = deviceName;
}

void DeviceProfileStore::clear()
{
    deviceEqMap_.clear();
    jackHeadphoneProfiles_.clear();
    savedPreviousOutput_.clear();
}

} // namespace hearGOD
