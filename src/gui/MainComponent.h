#pragma once
#include <juce_audio_devices/juce_audio_devices.h>
#include <juce_gui_basics/juce_gui_basics.h>
#include "HearGodAudioProcessor.h"
#include "EQGraph.h"
#include "MultiChannelMeter.h"
#include "HRIRPanel.h"
#include "LogPanel.h"
#include "SystemAudioSwitch.h"
#include "TrayController.h"
#include "hearGOD/device_profile_store.h"
#include "hearGOD/sofa_loader.h"
#include "hearGOD/peq_parser.h"
#include "hearGOD/autoeq_optimizer.h"
#include "hearGOD/autoeq_catalog.h"
#include "AutoEqPicker.h"
#include "hearGOD/nuols_engine.h"
#include "hearGOD/dfe_compensator.h"
#include "hearGOD/head_tracker.h"
#include "hearGOD/tracking_controller.h"
#include "hearGOD/channel_layout.h"
#include "hearGOD/xrun_tracker.h"
#include "hearGOD/types.h"
#include <atomic>
#include <cstdint>
#include <map>
#include <memory>

namespace hearGOD {

class MainComponent : public juce::Component
                    , private juce::Timer
                    , public juce::ChangeListener
{
public:
    MainComponent();
    ~MainComponent() override;

    void paint(juce::Graphics& g) override;
    void resized() override;
    bool keyPressed(const juce::KeyPress& key) override;

    // TrayController accessors
    std::vector<TrayProfileItem> getTrayEQProfiles() const;
    bool isEQBypassed() const noexcept { return lastEqPath_.isEmpty(); }
    void selectEQProfileFromTray(int idx);
    void bypassEQFromTray();
    bool isStereoEqMode() const noexcept { return stereoEqMode_; }
    void setStereoEqModeFromTray(bool stereo);
    float getMasterGainDb() const noexcept { return processor_.config().masterGainDb; }
    void setMasterGainFromTray(float db);
    bool isAutoSwitchOutputEnabled() const noexcept { return autoSwitchOutput_; }
    void setAutoSwitchOutputEnabled(bool enabled);
    void logMessage(const juce::String& msg, LogPanel::Level lvl = LogPanel::Level::Info);

private:
    juce::AudioDeviceManager deviceManager_;
    HearGodAudioProcessor    processor_;

    // Right side deck: SOFA/spatial radar + devices + output meters + quick options
    HRIRPanel hrirPanel_;

    // Left main stage: EQ controls + graph
    EQGraph          eqGraph_;
    juce::ComboBox   eqProfileCombo_;
    juce::TextButton eqAddProfileBtn_;
    juce::TextButton eqRemoveProfileBtn_;
    juce::TextButton eqSaveProfileBtn_;
    juce::TextButton eqBrowseBtn_;
    juce::TextButton calcEqBtn_;
    juce::TextButton targetCurveBtn_;
    juce::TextButton rawFRBtn_;
    juce::TextButton abToggleBtn_;
    juce::TextButton abSetABtn_;
    juce::TextButton abSetBBtn_;
    juce::TextButton abBypassBtn_;
    juce::ComboBox   normFreqCombo_;
    juce::Slider     rawFROffsetSlider_;
    juce::Label      rawFROffsetLabel_;
    juce::Label      eqStatusLabel_;
    std::unique_ptr<juce::FileChooser> eqFileChooser_;
    std::unique_ptr<juce::FileChooser> autoEqSaveChooser_;
    std::unique_ptr<juce::FileChooser> targetFileChooser_;
    std::unique_ptr<juce::FileChooser> rawFRFileChooser_;

    FRCurve currentRawFR_;
    FRCurve currentTarget_;
    AutoEqCatalog autoEqCatalog_;
    bool          autoEqCatalogScanned_ = false;
    juce::String  lastAutoEqBrand_;

    enum class ABState { A, B, Bypass };
    ABState      abState_    = ABState::A;
    PEQPreset    eqPresetA_;
    PEQPreset    eqPresetB_;
    bool         hasPresetA_ = false;
    bool         hasPresetB_ = false;
    juce::String eqLabelA_;
    juce::String eqLabelB_;

    struct EQProfile {
        juce::String name;
        juce::String path;        // EQ .txt (may be empty)
        juce::String rawFRPath;
        juce::String targetPath;
        float rawFROffset = 0.0f;
        int normFreqIdx = 7;      // 7 = 300-3k Avg
    };
    juce::Array<EQProfile> eqProfiles_;
    int activeProfileIdx_ = -1;

    // Output & diagnostics card
    MultiChannelMeter multiMeter_;
    juce::Label       xrunLabel_;
    juce::Label       latencyLabel_;
    juce::TextButton  detailMetersBtn_;
    bool              show16chMeters_ = false;

    // Log panel (collapsible, bottom)
    LogPanel         logPanel_;
    juce::TextButton logToggleBtn_;
    bool             logVisible_ = false;

    // Header & devices
    juce::ComboBox   inputDeviceCombo_;
    juce::ComboBox   outputDeviceCombo_;
    juce::Label      inDevLabel_;
    juce::Label      outDevLabel_;
    juce::TextButton modeBtn_;
    juce::TextButton swapLRBtn_;
    juce::Slider     masterGainSlider_;
    juce::Label      masterGainValueLabel_;
    juce::Label      statusBar_;
    bool             stereoEqMode_ = false;

    // Cached card bounds for clean Focus Deck painting
    juce::Rectangle<int> heroDeckBounds_;
    juce::Rectangle<int> devicesCardBounds_;
    juce::Rectangle<int> meterCardBounds_;
    juce::Rectangle<int> quickCardBounds_;

    // Head tracking
    std::shared_ptr<SOFALoader>         sofa_;
    std::shared_ptr<std::atomic<uint64_t>> sofaLoadGen_ =
        std::make_shared<std::atomic<uint64_t>>(0);
    HeadTracker                         headTracker_;
    std::unique_ptr<TrackingController> trackingCtl_;
    juce::TextButton                    headTrackBtn_;

    XrunTracker   xrunTracker_;
    int           lastXruns_           = 0;
    int           lastDisplayedXruns_  = -1;
    double        lastDisplayedSr_     = -1.0;
    int           lastDisplayedFrames_ = -1;
    juce::String  lastHeadTrackText_;
    int           activeInputChannels_ = MAX_CHANNELS;
    juce::String  lastSofaPath_;
    std::map<std::string, bool> dfeBySofa_;
    bool          currentSofaDfe_ = true;
    juce::String  lastEqPath_;
    juce::String  lastRawFRPath_;
    juce::String  lastRawFRRig_;
    juce::String  lastTargetPath_;

    // Persistent GUI state
    juce::PropertiesFile::Options propsOptions_;
    std::unique_ptr<juce::PropertiesFile> props_;

    // Daily-driver state (per-device EQ, 3.5 mm jack prompt, system output auto-switch)
    DeviceProfileStore deviceProfiles_;
    bool               autoSwitchOutput_ = true;
    bool               restoringState_   = false;
    juce::String       savedSystemOutputDevice_;
    juce::String       lastActiveOutputDevice_;

    void saveState();
    void restoreState();
    void saveDeviceProfiles();
    void restoreDeviceProfiles();

    juce::String currentOutputDeviceName() const;
    void setStereoEqMode(bool stereo);
    void applyEQByPath(const juce::File& f);
    void recordEQForCurrentOutputDevice(const juce::File& f);
    void handleOutputDeviceChanged(const juce::String& deviceName);
    void showJackProfilePrompt();
    void performAutoSwitchSystemOutput();
    void restoreSystemOutputOnQuit();

    void timerCallback() override;
    void changeListenerCallback(juce::ChangeBroadcaster*) override;
    void mouseUp(const juce::MouseEvent& event) override;
    void resetXruns();
    void setupDeviceManager();
    void setupControls();
    void populateDeviceCombos();
    void applyDeviceSelection();
    void refreshInputChannelLayout();
    void handleSampleRateChanged(double newSampleRate);
    double activeSampleRate() const noexcept;
    bool resolveDfeForSofa(const juce::String& path) const;
    void loadSOFA(const juce::File& f);
    void loadEQ(const juce::File& f);
    void addEQProfile(const juce::File& f);
    void removeActiveEQProfile();
    void selectEQProfile(int idx);
    void saveProfiles();
    void restoreProfiles();
    void saveActiveProfile();
    void loadTargetCurve(const juce::File& f);
    void loadRawFR(const juce::File& f);
    void ensureAutoEqCatalog();
    void openRawFRPicker();
    void openRawFRFileChooser();
    void openTargetPicker();
    void openTargetFileChooser();
    void calculateAutoEQ();
    void toggleABComparison();
    void setABSlot(bool isB);
    void setABState(ABState state);
    void applyActiveABPreset();
    void setMasterGainUi(float db, juce::NotificationType notify = juce::dontSendNotification);
    void applyNormSelection(int id);
    std::vector<std::pair<float, float>> parseFRFile(const juce::File& f);

    static constexpr int kHeaderH = 62;
    static constexpr int kStatusH = 30;
};

} // namespace hearGOD
