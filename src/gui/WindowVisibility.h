#pragma once
#include <juce_gui_basics/juce_gui_basics.h>

namespace hearGOD {

// Returns true when the component's window is hidden, minimized, not showing,
// or completely occluded by other windows (macOS NSWindowOcclusionStateVisible).
bool isWindowOccluded(const juce::Component* comp);

} // namespace hearGOD
