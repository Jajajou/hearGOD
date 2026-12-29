#include <gtest/gtest.h>
#include "hearGOD/device_profile_store.h"
#include "hearGOD/launch_agent.h"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>

using namespace hearGOD;

namespace {

struct TempDir {
    std::filesystem::path path;
    TempDir()
    {
        const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
        path = std::filesystem::temp_directory_path()
             / ("heargod_daily_driver_test_" + std::to_string(stamp));
        std::filesystem::create_directories(path);
    }
    ~TempDir()
    {
        std::error_code ec;
        std::filesystem::remove_all(path, ec);
    }
};

std::string readFileString(const std::filesystem::path& p)
{
    std::ifstream ifs(p);
    std::ostringstream oss;
    oss << ifs.rdbuf();
    return oss.str();
}

} // namespace

// ---------------------------------------------------------------------------
// 1. DeviceProfileStore — per-device EQ recall
// ---------------------------------------------------------------------------

TEST(DailyDriverDeviceProfileStore, RemembersAndRecallsEQPerOutputDevice)
{
    DeviceProfileStore store;

    EXPECT_TRUE(store.eqForDevice("External Headphones").empty());

    store.setDeviceEQ("External Headphones", "/eq/hd650.txt");
    store.setDeviceEQ("FiiO K7", "/eq/arya.txt");

    EXPECT_EQ(store.eqForDevice("External Headphones"), "/eq/hd650.txt");
    EXPECT_EQ(store.eqForDevice("FiiO K7"), "/eq/arya.txt");
    EXPECT_TRUE(store.eqForDevice("MacBook Pro Speakers").empty());

    // Overwriting device EQ replaces prior mapping
    store.setDeviceEQ("External Headphones", "/eq/iem.txt");
    EXPECT_EQ(store.eqForDevice("External Headphones"), "/eq/iem.txt");

    // Empty EQ path clears mapping (Bypass)
    store.setDeviceEQ("External Headphones", "");
    EXPECT_TRUE(store.eqForDevice("External Headphones").empty());
    EXPECT_EQ(store.deviceEQMap().size(), 1u);

    // Empty device name is ignored
    store.setDeviceEQ("", "/eq/ignored.txt");
    EXPECT_EQ(store.deviceEQMap().size(), 1u);
}

// ---------------------------------------------------------------------------
// 2. DeviceProfileStore — 3.5 mm jack prompt trigger
// ---------------------------------------------------------------------------

TEST(DailyDriverDeviceProfileStore, JackPromptTriggersOnlyForExternalHeadphonesWithTwoPlusProfiles)
{
    DeviceProfileStore store;

    EXPECT_TRUE(DeviceProfileStore::isExternalHeadphones("External Headphones"));
    EXPECT_TRUE(DeviceProfileStore::isExternalHeadphones("External Headphones (Built-in)"));
    EXPECT_FALSE(DeviceProfileStore::isExternalHeadphones("FiiO K7"));
    EXPECT_FALSE(DeviceProfileStore::isExternalHeadphones("MacBook Pro Speakers"));

    // 0 profiles -> no prompt
    EXPECT_FALSE(store.needsJackPrompt("External Headphones"));

    // 1 profile -> no prompt yet
    store.recordJackProfile("HD 650", "/eq/hd650.txt");
    EXPECT_EQ(store.jackHeadphoneProfiles().size(), 1u);
    EXPECT_FALSE(store.needsJackPrompt("External Headphones"));

    // Duplicate path must not inflate count
    store.recordJackProfile("HD 650 Updated", "/eq/hd650.txt");
    ASSERT_EQ(store.jackHeadphoneProfiles().size(), 1u);
    EXPECT_EQ(store.jackHeadphoneProfiles()[0].name, "HD 650 Updated");
    EXPECT_FALSE(store.needsJackPrompt("External Headphones"));

    // 2nd distinct profile -> prompt triggers for External Headphones only
    store.recordJackProfile("Moondrop Blessing 3", "/eq/blessing3.txt");
    EXPECT_EQ(store.jackHeadphoneProfiles().size(), 2u);
    EXPECT_TRUE(store.needsJackPrompt("External Headphones"));
    EXPECT_FALSE(store.needsJackPrompt("FiiO K7"));

    // Removing a profile drops below 2 -> prompt stops triggering
    store.removeJackProfile("/eq/hd650.txt");
    EXPECT_EQ(store.jackHeadphoneProfiles().size(), 1u);
    EXPECT_FALSE(store.needsJackPrompt("External Headphones"));
}

// ---------------------------------------------------------------------------
// 3. System output auto-switch & crash/quit restore logic
// ---------------------------------------------------------------------------

TEST(DailyDriverAutoSwitch, IdentifiesBlackHoleAndSavesOnlyRealOutputs)
{
    EXPECT_TRUE(DeviceProfileStore::isBlackHoleDevice("BlackHole 16ch"));
    EXPECT_TRUE(DeviceProfileStore::isBlackHoleDevice("BlackHole 2ch"));
    EXPECT_FALSE(DeviceProfileStore::isBlackHoleDevice("External Headphones"));
    EXPECT_FALSE(DeviceProfileStore::isBlackHoleDevice(""));

    EXPECT_TRUE(DeviceProfileStore::shouldSavePreviousOutput("External Headphones"));
    EXPECT_TRUE(DeviceProfileStore::shouldSavePreviousOutput("MacBook Pro Speakers"));
    EXPECT_FALSE(DeviceProfileStore::shouldSavePreviousOutput("BlackHole 16ch"));
    EXPECT_FALSE(DeviceProfileStore::shouldSavePreviousOutput("BlackHole 2ch"));
    EXPECT_FALSE(DeviceProfileStore::shouldSavePreviousOutput(""));
}

TEST(DailyDriverAutoSwitch, RestoresOnQuitOnlyWhenStillOnBlackHoleAndPreviousIsValid)
{
    // Normal quit: current default is BlackHole 16ch, saved previous was External Headphones -> restore!
    EXPECT_TRUE(DeviceProfileStore::shouldRestoreOnQuit("BlackHole 16ch", "External Headphones"));
    EXPECT_TRUE(DeviceProfileStore::shouldRestoreOnQuit("BlackHole 2ch", "FiiO K7"));

    // User manually switched output away from BlackHole before quitting -> do NOT yank it back
    EXPECT_FALSE(DeviceProfileStore::shouldRestoreOnQuit("MacBook Pro Speakers", "External Headphones"));
    EXPECT_FALSE(DeviceProfileStore::shouldRestoreOnQuit("External Headphones", "External Headphones"));

    // Saved previous is empty or was itself BlackHole (e.g. after crash) -> do NOT restore
    EXPECT_FALSE(DeviceProfileStore::shouldRestoreOnQuit("BlackHole 16ch", ""));
    EXPECT_FALSE(DeviceProfileStore::shouldRestoreOnQuit("BlackHole 16ch", "BlackHole 16ch"));
    EXPECT_FALSE(DeviceProfileStore::shouldRestoreOnQuit("BlackHole 16ch", "BlackHole 2ch"));

    // Current default unknown/empty -> do NOT restore
    EXPECT_FALSE(DeviceProfileStore::shouldRestoreOnQuit("", "External Headphones"));
}

// ---------------------------------------------------------------------------
// 4. LaunchAgentHelper — plist generation, detection, removal in temp dir
// ---------------------------------------------------------------------------

TEST(DailyDriverLaunchAgent, CreatesDetectsAndRemovesPlistInTempDirectory)
{
    TempDir tmp;
    const auto execPath = std::filesystem::path("/Applications/hearGOD.app/Contents/MacOS/hearGOD");
    const auto plistFile = launchAgentPlistPath(tmp.path);

    EXPECT_FALSE(isLaunchAtLoginEnabled(tmp.path));
    EXPECT_FALSE(std::filesystem::exists(plistFile));

    // Enable -> creates plist with valid XML and expected keys
    ASSERT_TRUE(setLaunchAtLogin(true, tmp.path, execPath));
    EXPECT_TRUE(isLaunchAtLoginEnabled(tmp.path));
    ASSERT_TRUE(std::filesystem::exists(plistFile));

    const std::string xml = readFileString(plistFile);
    EXPECT_NE(xml.find("<?xml version=\"1.0\""), std::string::npos);
    EXPECT_NE(xml.find("<plist version=\"1.0\">"), std::string::npos);
    EXPECT_NE(xml.find("<string>com.heargod.app</string>"), std::string::npos);
    EXPECT_NE(xml.find("<string>/Applications/hearGOD.app/Contents/MacOS/hearGOD</string>"),
              std::string::npos);
    EXPECT_NE(xml.find("<key>RunAtLoad</key>"), std::string::npos);
    EXPECT_NE(xml.find("<true/>"), std::string::npos);

    // Disable -> removes plist
    ASSERT_TRUE(setLaunchAtLogin(false, tmp.path, execPath));
    EXPECT_FALSE(isLaunchAtLoginEnabled(tmp.path));
    EXPECT_FALSE(std::filesystem::exists(plistFile));

    // Disabling again when already absent is idempotent and returns true
    EXPECT_TRUE(setLaunchAtLogin(false, tmp.path, execPath));
}
