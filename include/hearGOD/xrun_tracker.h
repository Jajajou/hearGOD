#pragma once

#include <algorithm>

namespace hearGOD {

// Tracks monotonic xrun counts across audio device restarts/reconfigurations
// and manual user resets. Intended for use on the message/UI thread.
class XrunTracker
{
public:
    // Update from AudioDeviceManager::getXRunCount() or AudioIODevice::getXRunCount().
    // Negative values (e.g. -1 when unsupported) are ignored without corrupting state.
    // If currentDeviceXruns < lastDevice_, assumes the device restarted/reset its counter
    // and banks the previous reading into accumulated_.
    void updateDeviceXruns(int currentDeviceXruns) noexcept
    {
        if (currentDeviceXruns < 0)
            return;

        if (currentDeviceXruns < lastDevice_)
            accumulated_ += lastDevice_;

        lastDevice_ = currentDeviceXruns;
    }

    // Total device-reported xruns since last reset().
    int deviceTotal() const noexcept
    {
        return std::max(0, accumulated_ + lastDevice_ - baseline_);
    }

    // Combined total of device-reported xruns and processor-side xruns.
    int totalXruns(int processorXruns = 0) const noexcept
    {
        return deviceTotal() + std::max(0, processorXruns);
    }

    // Clear the visible counter while keeping current device reading as baseline
    // so subsequent increments report only new xruns.
    void reset() noexcept
    {
        baseline_ = accumulated_ + lastDevice_;
    }

private:
    int accumulated_ = 0;
    int lastDevice_  = 0;
    int baseline_    = 0;
};

} // namespace hearGOD
