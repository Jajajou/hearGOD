#pragma once
#include <juce_gui_extra/juce_gui_extra.h>
#include <functional>
#include <vector>

namespace hearGOD {

struct TrayProfileItem {
    juce::String name;
    bool active = false;
};

struct TrayCallbacks {
    std::function<bool()>                         isWindowVisible;
    std::function<void()>                         toggleWindowVisible;
    std::function<std::vector<TrayProfileItem>()> getEQProfiles;
    std::function<bool()>                         isBypassEQ;
    std::function<void(int)>                      selectEQProfile;
    std::function<void()>                         bypassEQ;
    std::function<bool()>                         isStereoEqMode;
    std::function<void(bool)>                     setStereoEqMode;
    std::function<float()>                        getMasterGainDb;
    std::function<void(float)>                    setMasterGainDb;
    std::function<bool()>                         isAutoSwitchOutput;
    std::function<void(bool)>                     setAutoSwitchOutput;
    std::function<bool()>                         isLaunchAtLogin;
    std::function<void(bool)>                     setLaunchAtLogin;
    std::function<void()>                         quitApp;
};

// macOS menu bar tray icon & popup menu controller.
class TrayController : public juce::SystemTrayIconComponent
{
public:
    explicit TrayController(TrayCallbacks callbacks);
    ~TrayController() override = default;

    void mouseDown(const juce::MouseEvent& event) override;

private:
    TrayCallbacks callbacks_;

    void updateIcon();
    juce::PopupMenu buildMenu() const;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(TrayController)
};

} // namespace hearGOD
