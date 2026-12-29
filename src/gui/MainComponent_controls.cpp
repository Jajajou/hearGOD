#include "MainComponent.h"
#include <cmath>

namespace hearGOD {

static constexpr uint32_t kSurface  = 0xFF13151B;
static constexpr uint32_t kElevated = 0xFF222633;
static constexpr uint32_t kAccent   = 0xFF6D4AFF;
static constexpr uint32_t kText     = 0xFFF1F5F9;
static constexpr uint32_t kMuted    = 0xFF8A94A6;
static constexpr uint32_t kGreen    = 0xFF22C55E;

void MainComponent::setupControls()
{
    // Spatial stage / SOFA panel
    hrirPanel_.onSofaLoaded = [this](const juce::File& f) { loadSOFA(f); };
    addAndMakeVisible(hrirPanel_);

    // Header Master Gain slider + readout
    masterGainSlider_.setSliderStyle(juce::Slider::LinearHorizontal);
    masterGainSlider_.setRange(-40.0, 6.0, 0.5);
    masterGainSlider_.setValue(-9.5, juce::dontSendNotification);
    masterGainSlider_.setTextBoxStyle(juce::Slider::NoTextBox, false, 0, 0);
    masterGainSlider_.setColour(juce::Slider::thumbColourId, juce::Colour(kAccent));
    masterGainSlider_.setColour(juce::Slider::trackColourId, juce::Colour(kAccent));
    masterGainSlider_.setColour(juce::Slider::backgroundColourId, juce::Colour(kElevated));
    masterGainSlider_.setTooltip("Master Output Gain (dB)");
    masterGainSlider_.onValueChange = [this] {
        const float db = static_cast<float>(masterGainSlider_.getValue());
        masterGainValueLabel_.setText(juce::String(db, 1) + " dB", juce::dontSendNotification);
        processor_.setMasterGainDb(db);
        logPanel_.log("Master gain -> " + juce::String(db, 1) + " dB");
    };
    addAndMakeVisible(masterGainSlider_);

    masterGainValueLabel_.setColour(juce::Label::textColourId, juce::Colour(kText));
    masterGainValueLabel_.setFont(juce::Font(juce::FontOptions{}.withHeight(13.0f).withStyle("Bold")));
    masterGainValueLabel_.setJustificationType(juce::Justification::centredRight);
    masterGainValueLabel_.setText("-9.5 dB", juce::dontSendNotification);
    addAndMakeVisible(masterGainValueLabel_);

    // Main EQ graph
    addAndMakeVisible(eqGraph_);
    processor_.setWaveformSink(&eqGraph_,
        [](void* obj, const float* mono, int n) {
            static_cast<EQGraph*>(obj)->pushWaveformSamples(mono, n);
        });

    // Hero EQ profile combo
    eqProfileCombo_.setTextWhenNothingSelected("Select headphone EQ profile...");
    eqProfileCombo_.setEditableText(true);
    eqProfileCombo_.setColour(juce::ComboBox::backgroundColourId, juce::Colour(0xFF1A1D26));
    eqProfileCombo_.setColour(juce::ComboBox::textColourId,       juce::Colour(kText));
    eqProfileCombo_.setColour(juce::ComboBox::outlineColourId,    juce::Colour(0xFF272B38));
    eqProfileCombo_.setColour(juce::ComboBox::arrowColourId,      juce::Colour(kMuted));
    eqProfileCombo_.onChange = [this] {
        const int idx = eqProfileCombo_.getSelectedItemIndex();
        if (idx >= 0) {
            const juce::String newName = eqProfileCombo_.getText().trim();
            if (newName.isNotEmpty() && newName != eqProfiles_[idx].name) {
                eqProfiles_.getReference(idx).name = newName;
                eqProfileCombo_.changeItemText(idx + 1, newName);
                saveProfiles();
                logPanel_.log("Profile renamed: " + newName);
            }
            selectEQProfile(idx);
        }
    };
    addAndMakeVisible(eqProfileCombo_);

    // Secondary profile & curve buttons (visibly lighter than hero buttons)
    auto styleSecondaryBtn = [](juce::TextButton& b, uint32_t textCol = kMuted) {
        b.setColour(juce::TextButton::buttonColourId,  juce::Colour(0xFF151821));
        b.setColour(juce::TextButton::textColourOffId, juce::Colour(textCol));
    };

    eqAddProfileBtn_.setButtonText("+");
    eqAddProfileBtn_.setTooltip("Add EQ profile (.txt)");
    styleSecondaryBtn(eqAddProfileBtn_, kText);
    eqAddProfileBtn_.onClick = [this] {
        eqFileChooser_ = std::make_unique<juce::FileChooser>(
            "Add EQ profile",
            juce::File::getSpecialLocation(juce::File::userHomeDirectory), "*.txt");
        eqFileChooser_->launchAsync(
            juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
            [this](const juce::FileChooser& fc) {
                const auto f = fc.getResult();
                if (f.existsAsFile()) addEQProfile(f);
            });
    };
    addAndMakeVisible(eqAddProfileBtn_);

    eqRemoveProfileBtn_.setButtonText("-");
    eqRemoveProfileBtn_.setTooltip("Remove active EQ profile");
    styleSecondaryBtn(eqRemoveProfileBtn_, kText);
    eqRemoveProfileBtn_.onClick = [this] { removeActiveEQProfile(); };
    addAndMakeVisible(eqRemoveProfileBtn_);

    eqSaveProfileBtn_.setButtonText("Save");
    styleSecondaryBtn(eqSaveProfileBtn_, 0xFFA78BFA);
    eqSaveProfileBtn_.onClick = [this] { saveActiveProfile(); };
    addAndMakeVisible(eqSaveProfileBtn_);

    eqBrowseBtn_.setButtonText("Load EQ...");
    styleSecondaryBtn(eqBrowseBtn_, kMuted);
    eqBrowseBtn_.onClick = [this] {
        eqFileChooser_ = std::make_unique<juce::FileChooser>(
            "Open EQ preset",
            juce::File::getSpecialLocation(juce::File::userHomeDirectory), "*.txt");
        eqFileChooser_->launchAsync(
            juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
            [this](const juce::FileChooser& fc) {
                const auto f = fc.getResult();
                if (f.existsAsFile()) loadEQ(f);
            });
    };
    addAndMakeVisible(eqBrowseBtn_);

    rawFRBtn_.setButtonText("Raw FR...");
    styleSecondaryBtn(rawFRBtn_, 0xFF22D3EE);
    rawFRBtn_.onClick = [this] {
        rawFRFileChooser_ = std::make_unique<juce::FileChooser>(
            "Load headphone frequency response",
            juce::File::getSpecialLocation(juce::File::userHomeDirectory), "*.csv;*.txt");
        rawFRFileChooser_->launchAsync(
            juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
            [this](const juce::FileChooser& fc) {
                const auto f = fc.getResult();
                if (f.existsAsFile()) loadRawFR(f);
            });
    };
    addAndMakeVisible(rawFRBtn_);

    targetCurveBtn_.setButtonText("Target...");
    styleSecondaryBtn(targetCurveBtn_, 0xFFE2E8F0);
    targetCurveBtn_.onClick = [this] {
        targetFileChooser_ = std::make_unique<juce::FileChooser>(
            "Load target curve",
            juce::File::getSpecialLocation(juce::File::userHomeDirectory), "*.csv;*.txt");
        targetFileChooser_->launchAsync(
            juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
            [this](const juce::FileChooser& fc) {
                const auto f = fc.getResult();
                if (f.existsAsFile()) loadTargetCurve(f);
            });
    };
    addAndMakeVisible(targetCurveBtn_);

    // Hero Calc EQ button
    calcEqBtn_.setButtonText("Calc EQ");
    calcEqBtn_.setTooltip("Optimize Parametric EQ from Raw FR to Target");
    calcEqBtn_.setColour(juce::TextButton::buttonColourId,  juce::Colour(0xFF163242));
    calcEqBtn_.setColour(juce::TextButton::textColourOffId, juce::Colour(0xFF67E8F9));
    calcEqBtn_.onClick = [this] { calculateAutoEQ(); };
    addAndMakeVisible(calcEqBtn_);

    // Hero Loudness-matched A/B toggle
    abToggleBtn_.setButtonText("A/B");
    abToggleBtn_.setTooltip("Toggle loudness-matched A/B comparison (shortcut: B)");
    abToggleBtn_.setColour(juce::TextButton::buttonColourId,  juce::Colour(kElevated));
    abToggleBtn_.setColour(juce::TextButton::textColourOffId, juce::Colour(kText));
    abToggleBtn_.onClick = [this] { toggleABComparison(); };
    addAndMakeVisible(abToggleBtn_);

    abSetABtn_.setButtonText("Set A");
    styleSecondaryBtn(abSetABtn_, kText);
    abSetABtn_.onClick = [this] { setABSlot(false); };
    addAndMakeVisible(abSetABtn_);

    abSetBBtn_.setButtonText("Set B");
    styleSecondaryBtn(abSetBBtn_, kText);
    abSetBBtn_.onClick = [this] { setABSlot(true); };
    addAndMakeVisible(abSetBBtn_);

    abBypassBtn_.setButtonText("Bypass");
    styleSecondaryBtn(abBypassBtn_, kMuted);
    abBypassBtn_.onClick = [this] {
        setABState(abState_ == ABState::Bypass ? ABState::A : ABState::Bypass);
    };
    addAndMakeVisible(abBypassBtn_);

    // Norm combo — default ID 7 ("300-3k Avg") auto-aligns Raw FR and Target without manual Offset.
    normFreqCombo_.setColour(juce::ComboBox::backgroundColourId, juce::Colour(0xFF1A1D26));
    normFreqCombo_.setColour(juce::ComboBox::textColourId,       juce::Colour(kText));
    normFreqCombo_.setColour(juce::ComboBox::outlineColourId,    juce::Colour(0xFF272B38));
    normFreqCombo_.setColour(juce::ComboBox::arrowColourId,      juce::Colour(kMuted));
    normFreqCombo_.addItem("300-3k Avg", 7);
    normFreqCombo_.addItem("20 Hz",      1);
    normFreqCombo_.addItem("100 Hz",     2);
    normFreqCombo_.addItem("500 Hz",     3);
    normFreqCombo_.addItem("1 kHz",      4);
    normFreqCombo_.addItem("2 kHz",      5);
    normFreqCombo_.addItem("5 kHz",      6);
    normFreqCombo_.setSelectedId(7, juce::dontSendNotification);
    normFreqCombo_.onChange = [this] {
        applyNormSelection(normFreqCombo_.getSelectedId());
    };
    addAndMakeVisible(normFreqCombo_);

    rawFROffsetSlider_.setSliderStyle(juce::Slider::IncDecButtons);
    rawFROffsetSlider_.setRange(-20.0, 20.0, 0.5);
    rawFROffsetSlider_.setValue(0.0);
    rawFROffsetSlider_.setColour(juce::Slider::textBoxTextColourId,       juce::Colour(kText));
    rawFROffsetSlider_.setColour(juce::Slider::textBoxBackgroundColourId, juce::Colour(0xFF1A1D26));
    rawFROffsetSlider_.setColour(juce::Slider::textBoxOutlineColourId,    juce::Colour(0xFF272B38));
    rawFROffsetSlider_.setTextBoxStyle(juce::Slider::TextBoxLeft, false, 44, 22);
    rawFROffsetSlider_.onValueChange = [this] {
        eqGraph_.setRawFROffset(static_cast<float>(rawFROffsetSlider_.getValue()));
    };
    addAndMakeVisible(rawFROffsetSlider_);

    rawFROffsetLabel_.setColour(juce::Label::textColourId, juce::Colour(kMuted));
    rawFROffsetLabel_.setFont(juce::Font(juce::FontOptions{}.withHeight(11.5f)));
    rawFROffsetLabel_.setText("Offset", juce::dontSendNotification);
    addAndMakeVisible(rawFROffsetLabel_);

    eqStatusLabel_.setColour(juce::Label::textColourId, juce::Colour(kMuted));
    eqStatusLabel_.setFont(juce::Font(juce::FontOptions{}.withHeight(12.0f)));
    eqStatusLabel_.setText("No EQ preset", juce::dontSendNotification);
    addAndMakeVisible(eqStatusLabel_);

    // Meters & diagnostics
    multiMeter_.setCompactStereoOnly(true);
    addAndMakeVisible(multiMeter_);

    xrunLabel_.setColour(juce::Label::textColourId, juce::Colour(kGreen));
    xrunLabel_.setFont(juce::Font(juce::FontOptions{}.withHeight(11.5f).withStyle("Bold")));
    xrunLabel_.setJustificationType(juce::Justification::centredLeft);
    xrunLabel_.setText("Xruns: 0", juce::dontSendNotification);
    xrunLabel_.setTooltip("Click to reset xrun count");
    xrunLabel_.setMouseCursor(juce::MouseCursor::PointingHandCursor);
    xrunLabel_.addMouseListener(this, false);
    addAndMakeVisible(xrunLabel_);

    latencyLabel_.setColour(juce::Label::textColourId, juce::Colour(kMuted));
    latencyLabel_.setFont(juce::Font(juce::FontOptions{}.withHeight(11.5f)));
    latencyLabel_.setJustificationType(juce::Justification::centredRight);
    addAndMakeVisible(latencyLabel_);

    // Device selectors inside side-deck card
    inDevLabel_.setText("IN", juce::dontSendNotification);
    inDevLabel_.setColour(juce::Label::textColourId, juce::Colour(kMuted));
    inDevLabel_.setFont(juce::Font(juce::FontOptions{}.withHeight(11.5f).withStyle("Bold")));
    addAndMakeVisible(inDevLabel_);

    outDevLabel_.setText("OUT", juce::dontSendNotification);
    outDevLabel_.setColour(juce::Label::textColourId, juce::Colour(kMuted));
    outDevLabel_.setFont(juce::Font(juce::FontOptions{}.withHeight(11.5f).withStyle("Bold")));
    addAndMakeVisible(outDevLabel_);

    auto styleCombo = [](juce::ComboBox& c) {
        c.setColour(juce::ComboBox::backgroundColourId, juce::Colour(0xFF222633));
        c.setColour(juce::ComboBox::textColourId,       juce::Colour(kText));
        c.setColour(juce::ComboBox::outlineColourId,    juce::Colour(0xFF272B38));
        c.setColour(juce::ComboBox::arrowColourId,      juce::Colour(kMuted));
        c.setTextWhenNothingSelected("IN device...");
    };
    styleCombo(inputDeviceCombo_);
    styleCombo(outputDeviceCombo_);
    outputDeviceCombo_.setTextWhenNothingSelected("OUT device...");
    inputDeviceCombo_.onChange  = [this] { applyDeviceSelection(); };
    outputDeviceCombo_.onChange = [this] { applyDeviceSelection(); };
    addAndMakeVisible(inputDeviceCombo_);
    addAndMakeVisible(outputDeviceCombo_);
    populateDeviceCombos();

    // Hero Mode toggle
    modeBtn_.setButtonText("Binaural 9.1.6");
    modeBtn_.setClickingTogglesState(true);
    modeBtn_.setColour(juce::TextButton::buttonColourId,   juce::Colour(kAccent));
    modeBtn_.setColour(juce::TextButton::buttonOnColourId, juce::Colour(kElevated));
    modeBtn_.setColour(juce::TextButton::textColourOffId,  juce::Colour(kText));
    modeBtn_.onClick = [this] {
        setStereoEqMode(modeBtn_.getToggleState());
    };
    addAndMakeVisible(modeBtn_);

    // Quick option buttons
    swapLRBtn_.setButtonText("L/R Swap");
    swapLRBtn_.setClickingTogglesState(true);
    swapLRBtn_.setColour(juce::TextButton::buttonColourId,   juce::Colour(kElevated));
    swapLRBtn_.setColour(juce::TextButton::buttonOnColourId, juce::Colour(0xFF7C3AED));
    swapLRBtn_.setColour(juce::TextButton::textColourOffId,  juce::Colour(kText));
    swapLRBtn_.onClick = [this] {
        processor_.setSwapLR(swapLRBtn_.getToggleState());
    };
    addAndMakeVisible(swapLRBtn_);

    detailMetersBtn_.setButtonText("16ch");
    detailMetersBtn_.setTooltip("Expand 16-channel input meters");
    detailMetersBtn_.setClickingTogglesState(true);
    detailMetersBtn_.setColour(juce::TextButton::buttonColourId,   juce::Colour(kElevated));
    detailMetersBtn_.setColour(juce::TextButton::buttonOnColourId, juce::Colour(kAccent));
    detailMetersBtn_.setColour(juce::TextButton::textColourOffId,  juce::Colour(kText));
    detailMetersBtn_.onClick = [this] {
        show16chMeters_ = detailMetersBtn_.getToggleState();
        multiMeter_.setCompactStereoOnly(!show16chMeters_);
        resized();
    };
    addAndMakeVisible(detailMetersBtn_);

    headTrackBtn_.setButtonText("HT");
    headTrackBtn_.setTooltip("Head tracking UDP 4242 (future rework: #11)");
    headTrackBtn_.setClickingTogglesState(true);
    headTrackBtn_.setColour(juce::TextButton::buttonColourId,   juce::Colour(kElevated));
    headTrackBtn_.setColour(juce::TextButton::buttonOnColourId, juce::Colour(kGreen));
    headTrackBtn_.setColour(juce::TextButton::textColourOffId,  juce::Colour(kMuted));
    headTrackBtn_.onClick = [this] {
        if (headTrackBtn_.getToggleState()) {
            if (!headTracker_.start(4242))
                logPanel_.log("HeadTracker: UDP bind failed on port 4242", LogPanel::Level::Warn);
        } else {
            headTracker_.stop();
        }
    };
    addAndMakeVisible(headTrackBtn_);

    statusBar_.setColour(juce::Label::textColourId,       juce::Colour(kMuted));
    statusBar_.setColour(juce::Label::backgroundColourId, juce::Colour(kSurface));
    statusBar_.setFont(juce::Font(juce::FontOptions{}.withHeight(11.5f)));
    statusBar_.setText(juce::String("hearGOD v") + JUCE_APPLICATION_VERSION_STRING
                       + "  ·  Shortcut: B for loudness-matched A/B",
                       juce::dontSendNotification);
    statusBar_.setJustificationType(juce::Justification::centredLeft);
    addAndMakeVisible(statusBar_);

    addAndMakeVisible(logPanel_);
    logPanel_.setVisible(false);

    logToggleBtn_.setButtonText("Logs");
    logToggleBtn_.setClickingTogglesState(true);
    logToggleBtn_.setColour(juce::TextButton::buttonColourId,   juce::Colour(kElevated));
    logToggleBtn_.setColour(juce::TextButton::buttonOnColourId, juce::Colour(kAccent));
    logToggleBtn_.setColour(juce::TextButton::textColourOffId,  juce::Colour(kText));
    logToggleBtn_.onClick = [this] {
        logVisible_ = logToggleBtn_.getToggleState();
        logPanel_.setVisible(logVisible_);
        resized();
    };
    addAndMakeVisible(logToggleBtn_);

    logPanel_.log(juce::String("hearGOD v") + JUCE_APPLICATION_VERSION_STRING + " started");
}

void MainComponent::applyNormSelection(int id)
{
    if (id == 7) {
        eqGraph_.setBandNorm(true);
        return;
    }
    constexpr float kFreqs[] = { 20.0f, 100.0f, 500.0f, 1000.0f, 2000.0f, 5000.0f };
    const int idx = id - 1;
    if (idx >= 0 && idx < 6)
        eqGraph_.setNormFreq(kFreqs[idx]);
}

void MainComponent::setMasterGainUi(float db, juce::NotificationType notify)
{
    masterGainSlider_.setValue(db, notify);
    masterGainValueLabel_.setText(juce::String(db, 1) + " dB", juce::dontSendNotification);
}

void MainComponent::setStereoEqMode(bool stereo)
{
    stereoEqMode_ = stereo;
    modeBtn_.setToggleState(stereoEqMode_, juce::dontSendNotification);
    modeBtn_.setButtonText(stereoEqMode_ ? "Stereo EQ" : "Binaural 9.1.6");
    processor_.setStereoEqMode(stereoEqMode_);
    multiMeter_.setActiveChannels(stereoEqMode_ ? 2 : activeInputChannels_);
    hrirPanel_.setStereoMode(stereoEqMode_);

    const juce::String targetDevice = stereoEqMode_ ? "BlackHole 2ch" : "BlackHole 16ch";

    deviceManager_.removeAudioCallback(&processor_);

    if (autoSwitchOutput_) {
        const juce::String curDefault = getDefaultSystemOutputDeviceName();
        if (DeviceProfileStore::shouldSavePreviousOutput(curDefault.toStdString())) {
            savedSystemOutputDevice_ = curDefault;
            deviceProfiles_.setSavedPreviousOutput(curDefault.toStdString());
            if (props_) {
                props_->setValue("savedSystemOutput", savedSystemOutputDevice_);
                props_->saveIfNeeded();
            }
        }
    }

    const bool ok = setSystemOutputDevice(targetDevice);
    logPanel_.log(ok ? ("System output -> " + targetDevice)
                     : ("WARNING: " + targetDevice + " not found"),
                  ok ? LogPanel::Level::Info : LogPanel::Level::Warn);

    for (int i = 1; i <= inputDeviceCombo_.getNumItems(); ++i) {
        if (inputDeviceCombo_.getItemText(i - 1).startsWith(targetDevice)) {
            inputDeviceCombo_.setSelectedId(i, juce::dontSendNotification);
            break;
        }
    }

    juce::Component::SafePointer<MainComponent> safeThis(this);
    juce::Timer::callAfterDelay(200, [safeThis] {
        if (!safeThis) return;
        safeThis->applyDeviceSelection();
        safeThis->deviceManager_.addAudioCallback(&safeThis->processor_);
    });

    logPanel_.log(juce::String("Mode -> ") + (stereoEqMode_ ? "Stereo EQ" : "Binaural 9.1.6"));
}

void MainComponent::setStereoEqModeFromTray(bool stereo)
{
    if (stereoEqMode_ == stereo)
        return;
    setStereoEqMode(stereo);
}

void MainComponent::setMasterGainFromTray(float db)
{
    setMasterGainUi(db, juce::dontSendNotification);
    processor_.setMasterGainDb(db);
    logPanel_.log("Master gain -> " + juce::String(db, 1) + " dB");
}

} // namespace hearGOD
