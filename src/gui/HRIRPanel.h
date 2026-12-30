#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include "hearGOD/speaker_radar.h"
#include "hearGOD/types.h"
#include <array>
#include <functional>
#include <vector>

namespace hearGOD {

struct ChannelMappingRow {
    const char* tag;
    const char* name;
    float azimuth;
    float elevation;
    bool  isLFE   = false;
    bool  isValid = true;
};

// Side-deck spatial card: SOFA loader/info + live interactive top-down 16-speaker radar.
class HRIRPanel : public juce::Component
{
public:
    std::function<void(const juce::File&)> onSofaLoaded;
    std::function<void(bool)>              onDfeToggled;

    HRIRPanel();
    ~HRIRPanel() override = default;

    void showSOFAInfo(const juce::String& path, int measurementCount,
                      int irLength, int sampleRate);
    void showLoading(const juce::String& fileName);
    void showError(const juce::String& msg);
    void setDfeEnabled(bool enabled);
    void setChannelLayout(const ChannelMap& map, int activeChannels);
    void setChannelMapping(const std::vector<ChannelMappingRow>& rows);
    void setNumChannels(int n);
    void setStereoMode(bool isStereo);

    // Feed live per-slot input peak (linear) and advance smoothed glow at 30 Hz.
    void setInputPeak(int slot, float linear) noexcept;
    void tickPeaks();

    void paint(juce::Graphics& g) override;
    void resized() override;
    void mouseDown(const juce::MouseEvent& e) override;

private:
    juce::TextButton dfeBtn_;
    juce::TextButton browseBtn_;
    juce::Label      sofaNameLabel_;
    juce::Label      sofaMetaLabel_;
    juce::Label      sofaStatusLabel_;
    juce::Label      selectedSpeakerLabel_;

    std::vector<ChannelMappingRow> rows_;
    std::array<float, MAX_CHANNELS> rawPeaks_{};
    std::array<float, MAX_CHANNELS> glow_{};
    std::vector<juce::Point<float>> nodeCenters_;
    int  numChannels_  = 16;
    bool stereoMode_   = false;
    bool sofaLoaded_   = false;
    int  selectedSlot_ = -1;

    juce::Font titleFont_;
    juce::Font tagFont_;

    std::unique_ptr<juce::FileChooser> fileChooser_;

    void openFilePicker();
    void updateDfeButtonStyle();
    void refreshSofaStatusText();
    void styleLabel(juce::Label& l, juce::Colour c, float sz, bool bold = false);
    void updateSelectedReadout();
};

} // namespace hearGOD
