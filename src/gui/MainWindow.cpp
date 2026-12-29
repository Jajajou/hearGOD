#include "MainWindow.h"
#include "hearGOD/launch_agent.h"

namespace hearGOD {

namespace {

std::filesystem::path resolveAppExecutablePath()
{
    const juce::File installed("/Applications/hearGOD.app/Contents/MacOS/hearGOD");
    if (installed.existsAsFile())
        return std::filesystem::path(installed.getFullPathName().toStdString());

    return std::filesystem::path(
        juce::File::getSpecialLocation(juce::File::currentExecutableFile)
            .getFullPathName()
            .toStdString());
}

} // namespace

MainWindow::MainWindow(const juce::String& name)
    : DocumentWindow(name,
                     juce::Colour(0xFF0D0D0F),
                     DocumentWindow::allButtons)
{
    setUsingNativeTitleBar(true);
    auto* mc = new MainComponent();
    setContentOwned(mc, true);
    setResizable(true, false);
    setResizeLimits(720, 480, 1920, 1200);
    centreWithSize(getWidth(), getHeight());
    setVisible(true);

    juce::Component::SafePointer<MainWindow> safeWin(this);
    juce::Component::SafePointer<MainComponent> safeMc(mc);

    TrayCallbacks callbacks;
    callbacks.isWindowVisible = [safeWin] {
        return safeWin ? safeWin->isVisible() : false;
    };
    callbacks.toggleWindowVisible = [safeWin] {
        if (safeWin)
            safeWin->toggleWindowVisibility();
    };
    callbacks.getEQProfiles = [safeMc] {
        return safeMc ? safeMc->getTrayEQProfiles() : std::vector<TrayProfileItem>{};
    };
    callbacks.isBypassEQ = [safeMc] {
        return safeMc ? safeMc->isEQBypassed() : true;
    };
    callbacks.selectEQProfile = [safeMc](int idx) {
        if (safeMc)
            safeMc->selectEQProfileFromTray(idx);
    };
    callbacks.bypassEQ = [safeMc] {
        if (safeMc)
            safeMc->bypassEQFromTray();
    };
    callbacks.isStereoEqMode = [safeMc] {
        return safeMc ? safeMc->isStereoEqMode() : false;
    };
    callbacks.setStereoEqMode = [safeMc](bool stereo) {
        if (safeMc)
            safeMc->setStereoEqModeFromTray(stereo);
    };
    callbacks.getMasterGainDb = [safeMc] {
        return safeMc ? safeMc->getMasterGainDb() : -9.5f;
    };
    callbacks.setMasterGainDb = [safeMc](float db) {
        if (safeMc)
            safeMc->setMasterGainFromTray(db);
    };
    callbacks.isAutoSwitchOutput = [safeMc] {
        return safeMc ? safeMc->isAutoSwitchOutputEnabled() : true;
    };
    callbacks.setAutoSwitchOutput = [safeMc](bool enabled) {
        if (safeMc)
            safeMc->setAutoSwitchOutputEnabled(enabled);
    };
    callbacks.isLaunchAtLogin = [] {
        return isLaunchAtLoginEnabled(defaultLaunchAgentsDir());
    };
    callbacks.setLaunchAtLogin = [safeMc](bool enabled) {
        const bool ok = setLaunchAtLogin(enabled, defaultLaunchAgentsDir(),
                                         resolveAppExecutablePath());
        if (safeMc) {
            safeMc->logMessage(
                ok ? (juce::String("Launch at Login ") + (enabled ? "enabled" : "disabled"))
                   : "Failed to update Launch at Login plist",
                ok ? LogPanel::Level::Info : LogPanel::Level::Warn);
        }
    };
    callbacks.quitApp = [] {
        if (auto* app = juce::JUCEApplication::getInstance())
            app->systemRequestedQuit();
    };

    tray_ = std::make_unique<TrayController>(std::move(callbacks));
}

MainWindow::~MainWindow()
{
    tray_.reset();
}

void MainWindow::closeButtonPressed()
{
    setVisible(false);
}

void MainWindow::toggleWindowVisibility()
{
    if (isVisible()) {
        setVisible(false);
    } else {
        setVisible(true);
        toFront(true);
    }
}

} // namespace hearGOD
