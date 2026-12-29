#include "TrayController.h"
#include <cmath>

namespace hearGOD {

namespace {

juce::Image renderTrayIcon(bool templateOnly)
{
    constexpr int kSize = 22;
    juce::Image img(juce::Image::ARGB, kSize, kSize, true);
    juce::Graphics g(img);

    const juce::Colour fg = templateOnly
        ? juce::Colour(0xFF000000)
        : juce::Colour(0xFF7C5CBF);

    g.setColour(fg);

    // Headphone headband arc
    juce::Path headband;
    headband.addCentredArc(11.0f, 11.5f, 6.5f, 6.5f, 0.0f,
                           -juce::MathConstants<float>::halfPi,
                            juce::MathConstants<float>::halfPi,
                           true);
    g.strokePath(headband, juce::PathStrokeType(2.1f, juce::PathStrokeType::curved,
                                                juce::PathStrokeType::rounded));

    // Left & right earcups
    g.fillRoundedRectangle(2.6f, 10.5f, 3.6f, 7.2f, 1.6f);
    g.fillRoundedRectangle(15.8f, 10.5f, 3.6f, 7.2f, 1.6f);

    // Inner spatial wave arc + center dot
    juce::Path wave;
    wave.addCentredArc(11.0f, 13.8f, 3.0f, 3.0f, 0.0f,
                       -0.95f, 0.95f, true);
    g.strokePath(wave, juce::PathStrokeType(1.4f, juce::PathStrokeType::curved,
                                            juce::PathStrokeType::rounded));
    g.fillEllipse(9.9f, 13.6f, 2.2f, 2.2f);

    return img;
}

juce::String formatGainLabel(float db)
{
    if (std::abs(db - (-9.5f)) < 0.05f)
        return "-9.5 dB";
    return juce::String(static_cast<int>(std::round(db))) + " dB";
}

} // namespace

TrayController::TrayController(TrayCallbacks callbacks)
    : callbacks_(std::move(callbacks))
{
    updateIcon();
    setIconTooltip("hearGOD");
}

void TrayController::updateIcon()
{
    const auto colourImg   = renderTrayIcon(false);
    const auto templateImg = renderTrayIcon(true);
    setIconImage(colourImg, templateImg);
}

juce::PopupMenu TrayController::buildMenu() const
{
    juce::PopupMenu menu;

    const bool visible = callbacks_.isWindowVisible ? callbacks_.isWindowVisible() : true;
    menu.addItem(visible ? "Hide Window" : "Show Window", true, false, [this] {
        if (callbacks_.toggleWindowVisible)
            callbacks_.toggleWindowVisible();
    });

    menu.addSeparator();

    // EQ Profiles submenu
    {
        juce::PopupMenu eqMenu;
        const bool isBypass = callbacks_.isBypassEQ ? callbacks_.isBypassEQ() : true;
        eqMenu.addItem("No EQ (Bypass)", true, isBypass, [this] {
            if (callbacks_.bypassEQ)
                callbacks_.bypassEQ();
        });

        const auto profiles = callbacks_.getEQProfiles
            ? callbacks_.getEQProfiles()
            : std::vector<TrayProfileItem>{};

        if (!profiles.empty()) {
            eqMenu.addSeparator();
            for (int i = 0; i < static_cast<int>(profiles.size()); ++i) {
                const auto& p = profiles[static_cast<size_t>(i)];
                eqMenu.addItem(p.name, true, p.active, [this, i] {
                    if (callbacks_.selectEQProfile)
                        callbacks_.selectEQProfile(i);
                });
            }
        }
        menu.addSubMenu("EQ Profiles", eqMenu);
    }

    // Mode toggle (Binaural / Stereo EQ)
    {
        const bool stereo = callbacks_.isStereoEqMode ? callbacks_.isStereoEqMode() : false;
        menu.addItem(stereo ? "Mode: Stereo EQ (Switch to Binaural)"
                            : "Mode: Binaural (Switch to Stereo EQ)",
                     true, false, [this, stereo] {
            if (callbacks_.setStereoEqMode)
                callbacks_.setStereoEqMode(!stereo);
        });
    }

    // Master Gain presets
    {
        const float curGain = callbacks_.getMasterGainDb ? callbacks_.getMasterGainDb() : -9.5f;
        juce::PopupMenu gainMenu;
        constexpr float kPresets[] = { -18.0f, -12.0f, -9.5f, -6.0f, -3.0f, 0.0f };
        for (float db : kPresets) {
            const bool ticked = std::abs(curGain - db) < 0.2f;
            gainMenu.addItem(formatGainLabel(db), true, ticked, [this, db] {
                if (callbacks_.setMasterGainDb)
                    callbacks_.setMasterGainDb(db);
            });
        }
        menu.addSubMenu("Master Gain (" + juce::String(curGain, 1) + " dB)", gainMenu);
    }

    menu.addSeparator();

    // Auto-switch System Output toggle
    {
        const bool autoSw = callbacks_.isAutoSwitchOutput ? callbacks_.isAutoSwitchOutput() : true;
        menu.addItem("Auto-switch System Output", true, autoSw, [this, autoSw] {
            if (callbacks_.setAutoSwitchOutput)
                callbacks_.setAutoSwitchOutput(!autoSw);
        });
    }

    // Launch at Login toggle
    {
        const bool launchLogin = callbacks_.isLaunchAtLogin ? callbacks_.isLaunchAtLogin() : false;
        menu.addItem("Launch at Login", true, launchLogin, [this, launchLogin] {
            if (callbacks_.setLaunchAtLogin)
                callbacks_.setLaunchAtLogin(!launchLogin);
        });
    }

    menu.addSeparator();

    menu.addItem("Quit hearGOD", true, false, [this] {
        if (callbacks_.quitApp)
            callbacks_.quitApp();
    });

    return menu;
}

void TrayController::mouseDown(const juce::MouseEvent& /*event*/)
{
    const auto menu = buildMenu();
#if JUCE_MAC
    showDropdownMenu(menu);
#else
    menu.showMenuAsync(juce::PopupMenu::Options());
#endif
}

} // namespace hearGOD
