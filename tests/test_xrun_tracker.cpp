#include <gtest/gtest.h>
#include "hearGOD/xrun_tracker.h"

using namespace hearGOD;

TEST(XrunTracker, NormalMonotonicIncrements)
{
    XrunTracker tracker;
    EXPECT_EQ(tracker.deviceTotal(), 0);
    EXPECT_EQ(tracker.totalXruns(0), 0);

    tracker.updateDeviceXruns(0);
    EXPECT_EQ(tracker.deviceTotal(), 0);

    tracker.updateDeviceXruns(2);
    EXPECT_EQ(tracker.deviceTotal(), 2);

    tracker.updateDeviceXruns(5);
    EXPECT_EQ(tracker.deviceTotal(), 5);
    EXPECT_EQ(tracker.totalXruns(0), 5);
}

TEST(XrunTracker, UnsupportedNegativeReadingDoesNotCorruptCount)
{
    XrunTracker tracker;
    tracker.updateDeviceXruns(-1);
    EXPECT_EQ(tracker.deviceTotal(), 0);

    tracker.updateDeviceXruns(3);
    EXPECT_EQ(tracker.deviceTotal(), 3);

    tracker.updateDeviceXruns(-1);
    EXPECT_EQ(tracker.deviceTotal(), 3);

    tracker.updateDeviceXruns(4);
    EXPECT_EQ(tracker.deviceTotal(), 4);
}

TEST(XrunTracker, DeviceRestartBanksPreviousTotal)
{
    XrunTracker tracker;
    tracker.updateDeviceXruns(5);
    EXPECT_EQ(tracker.deviceTotal(), 5);

    // Device restarted / reconfigured and counter reset to 0 then incremented to 3.
    tracker.updateDeviceXruns(0);
    EXPECT_EQ(tracker.deviceTotal(), 5);

    tracker.updateDeviceXruns(3);
    EXPECT_EQ(tracker.deviceTotal(), 8);

    // Second restart: 8 total + 2 after restart = 10.
    tracker.updateDeviceXruns(1);
    EXPECT_EQ(tracker.deviceTotal(), 9);
    tracker.updateDeviceXruns(2);
    EXPECT_EQ(tracker.deviceTotal(), 10);
}

TEST(XrunTracker, ResetZeroesVisibleCountAndPreservesFutureDeltas)
{
    XrunTracker tracker;
    tracker.updateDeviceXruns(5);
    EXPECT_EQ(tracker.deviceTotal(), 5);

    tracker.reset();
    EXPECT_EQ(tracker.deviceTotal(), 0);
    EXPECT_EQ(tracker.totalXruns(0), 0);

    // Device still reports 5 -> visible remains 0
    tracker.updateDeviceXruns(5);
    EXPECT_EQ(tracker.deviceTotal(), 0);

    // Device increments 5 -> 7 -> visible shows 2
    tracker.updateDeviceXruns(7);
    EXPECT_EQ(tracker.deviceTotal(), 2);

    // Device restarts after reset: 7 -> 0 -> 4 -> visible shows 4
    tracker.updateDeviceXruns(0);
    EXPECT_EQ(tracker.deviceTotal(), 2);
    tracker.updateDeviceXruns(4);
    EXPECT_EQ(tracker.deviceTotal(), 6);
}

TEST(XrunTracker, CombinesDeviceAndProcessorXruns)
{
    XrunTracker tracker;
    tracker.updateDeviceXruns(4);
    EXPECT_EQ(tracker.totalXruns(0), 4);
    EXPECT_EQ(tracker.totalXruns(3), 7);

    // Negative processor xruns cannot underflow total
    EXPECT_EQ(tracker.totalXruns(-2), 4);

    // Device restart + processor xruns
    tracker.updateDeviceXruns(1);
    EXPECT_EQ(tracker.totalXruns(2), 7);
}
