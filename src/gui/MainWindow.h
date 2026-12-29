#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include "MainComponent.h"
#include "TrayController.h"
#include <memory>

namespace hearGOD {

class MainWindow : public juce::DocumentWindow
{
public:
    explicit MainWindow(const juce::String& name);
    ~MainWindow() override;

    void closeButtonPressed() override;
    void toggleWindowVisibility();

private:
    std::unique_ptr<TrayController> tray_;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(MainWindow)
};

} // namespace hearGOD
