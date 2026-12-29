#pragma once
#include <filesystem>
#include <string>

namespace hearGOD {

inline constexpr const char* kLaunchAgentLabel     = "com.heargod.app";
inline constexpr const char* kLaunchAgentPlistName = "com.heargod.app.plist";

// Returns plistDir / "com.heargod.app.plist".
std::filesystem::path launchAgentPlistPath(const std::filesystem::path& plistDir);

// Generate macOS LaunchAgent XML plist content for the given app executable path.
std::string generateLaunchAgentPlist(const std::filesystem::path& execPath);

// Enable or disable Launch at Login by creating or removing the plist in plistDir.
bool setLaunchAtLogin(bool enabled,
                      const std::filesystem::path& plistDir,
                      const std::filesystem::path& execPath);

// Check whether the LaunchAgent plist exists in plistDir.
bool isLaunchAtLoginEnabled(const std::filesystem::path& plistDir);

// Returns $HOME/Library/LaunchAgents (for live GUI toggle only; never used in tests).
std::filesystem::path defaultLaunchAgentsDir();

} // namespace hearGOD
