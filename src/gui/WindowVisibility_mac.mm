#import <AppKit/AppKit.h>
#include "WindowVisibility.h"

namespace hearGOD {

bool isWindowOccluded(const juce::Component* comp)
{
    if (!comp || !comp->isVisible() || !comp->isShowing())
        return true;

    const auto* peer = comp->getPeer();
    if (!peer || peer->isMinimised())
        return true;

    auto* view = static_cast<NSView*>(peer->getNativeHandle());
    if (!view)
        return true;

    NSWindow* win = [view window];
    if (!win)
        return true;

    return ([win occlusionState] & NSWindowOcclusionStateVisible) == 0;
}

} // namespace hearGOD
