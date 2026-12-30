#include "HRIRPanel.h"
#include <algorithm>
#include <cmath>

namespace hearGOD {

static constexpr uint32_t kCardBg  = 0xFF1A1D26;
static constexpr uint32_t kBorder  = 0xFF272B38;
static constexpr uint32_t kAccent  = 0xFF6D4AFF;
static constexpr uint32_t kText    = 0xFFF1F5F9;
static constexpr uint32_t kMuted   = 0xFF8A94A6;
static constexpr uint32_t kGreen   = 0xFF22C55E;
static constexpr uint32_t kCyan    = 0xFF22D3EE;
static constexpr uint32_t kRed     = 0xFFEF4444;
static constexpr uint32_t kLFE     = 0xFF8B5CF6;

HRIRPanel::HRIRPanel()
    : titleFont_(juce::FontOptions{}.withHeight(11.5f).withStyle("Bold"))
    , tagFont_(juce::FontOptions{}.withHeight(10.5f).withStyle("Bold"))
{
    setChannelLayout(defaultAtmos916Layout(), MAX_CHANNELS);

    dfeBtn_.setButtonText("DFE");
    dfeBtn_.setClickingTogglesState(true);
    dfeBtn_.setToggleState(true, juce::dontSendNotification);
    dfeBtn_.setTooltip("Diffuse-Field EQ (OFF for already DF-equalized SOFAs like SADIE D1; ON for raw HRIRs like FABIAN)");
    dfeBtn_.onClick = [this] {
        updateDfeButtonStyle();
        if (onDfeToggled)
            onDfeToggled(dfeBtn_.getToggleState());
    };
    updateDfeButtonStyle();
    addAndMakeVisible(dfeBtn_);

    browseBtn_.setButtonText("Change SOFA");
    browseBtn_.onClick = [this] { openFilePicker(); };
    browseBtn_.setColour(juce::TextButton::buttonColourId,  juce::Colour(0xFF262B38));
    browseBtn_.setColour(juce::TextButton::textColourOffId, juce::Colour(kText));
    addAndMakeVisible(browseBtn_);

    styleLabel(sofaNameLabel_,   juce::Colour(kText),  13.0f, true);
    styleLabel(sofaMetaLabel_,   juce::Colour(kMuted), 11.5f);
    styleLabel(sofaStatusLabel_, juce::Colour(kMuted), 11.5f);
    sofaNameLabel_.setText("No SOFA file loaded", juce::dontSendNotification);
    addAndMakeVisible(sofaNameLabel_);
    addAndMakeVisible(sofaMetaLabel_);
    addAndMakeVisible(sofaStatusLabel_);

    styleLabel(selectedSpeakerLabel_, juce::Colour(kMuted), 11.5f);
    selectedSpeakerLabel_.setJustificationType(juce::Justification::centred);
    selectedSpeakerLabel_.setText("Tap a speaker node to inspect angle", juce::dontSendNotification);
    addAndMakeVisible(selectedSpeakerLabel_);
}

void HRIRPanel::styleLabel(juce::Label& l, juce::Colour c, float sz, bool bold)
{
    l.setColour(juce::Label::textColourId, c);
    l.setFont(juce::Font(juce::FontOptions{}.withHeight(sz)
                                            .withStyle(bold ? "Bold" : "Regular")));
    l.setJustificationType(juce::Justification::centredLeft);
}

void HRIRPanel::updateDfeButtonStyle()
{
    const bool on = dfeBtn_.getToggleState();
    dfeBtn_.setColour(juce::TextButton::buttonColourId,   juce::Colour(0xFF262B38));
    dfeBtn_.setColour(juce::TextButton::buttonOnColourId, juce::Colour(kAccent));
    dfeBtn_.setColour(juce::TextButton::textColourOffId,  juce::Colour(kMuted));
    dfeBtn_.setColour(juce::TextButton::textColourOnId,   juce::Colour(kText));
    dfeBtn_.setButtonText(on ? "DFE" : "DFE");
}

void HRIRPanel::setDfeEnabled(bool enabled)
{
    dfeBtn_.setToggleState(enabled, juce::dontSendNotification);
    updateDfeButtonStyle();
    refreshSofaStatusText();
}

void HRIRPanel::refreshSofaStatusText()
{
    if (!sofaLoaded_) return;
    sofaStatusLabel_.setText(
        juce::String("Loaded (") + layoutLabel(numChannels_, stereoMode_) + ") "
        + juce::String::fromUTF8("\xC2\xB7 ")
        + (dfeBtn_.getToggleState() ? "DFE ON" : "DFE OFF"),
        juce::dontSendNotification);
    sofaStatusLabel_.setColour(juce::Label::textColourId, juce::Colour(kGreen));
}

void HRIRPanel::setChannelLayout(const ChannelMap& map, int activeChannels)
{
    rows_.clear();
    rows_.reserve(MAX_CHANNELS);
    for (size_t i = 0; i < static_cast<size_t>(MAX_CHANNELS); ++i) {
        const bool valid = (map[i] != Channel::INVALID);
        const auto& info = speakerInfo(map[i]);
        rows_.push_back({
            info.tag,
            info.name,
            info.position.azimuth,
            info.position.elevation,
            info.isLFE,
            valid
        });
    }
    numChannels_ = std::clamp(activeChannels, 1, MAX_CHANNELS);
    nodeCenters_.assign(static_cast<size_t>(numChannels_), {});
    if (selectedSlot_ >= numChannels_) selectedSlot_ = -1;
    updateSelectedReadout();
    refreshSofaStatusText();
    repaint();
}

void HRIRPanel::setChannelMapping(const std::vector<ChannelMappingRow>& rows)
{
    rows_ = rows;
    nodeCenters_.assign(rows_.size(), {});
    repaint();
}

void HRIRPanel::setNumChannels(int n)
{
    numChannels_ = std::clamp(n, 1, MAX_CHANNELS);
    nodeCenters_.assign(static_cast<size_t>(numChannels_), {});
    refreshSofaStatusText();
    repaint();
}

void HRIRPanel::setStereoMode(bool isStereo)
{
    if (stereoMode_ != isStereo) {
        stereoMode_ = isStereo;
        refreshSofaStatusText();
        repaint();
    }
}

void HRIRPanel::setInputPeak(int slot, float linear) noexcept
{
    if (slot >= 0 && slot < MAX_CHANNELS)
        rawPeaks_[static_cast<size_t>(slot)] = linear;
}

void HRIRPanel::tickPeaks()
{
    bool changed = false;
    const int limit = std::min(numChannels_, MAX_CHANNELS);
    for (int i = 0; i < limit; ++i) {
        const auto idx = static_cast<size_t>(i);
        const float peak = rawPeaks_[idx];
        // Map [-55..0 dBFS] -> [0..1]
        float norm = 0.0f;
        if (peak > 0.0018f) {
            const float db = 20.0f * std::log10(peak);
            norm = std::clamp((db + 55.0f) / 55.0f, 0.0f, 1.0f);
        }
        const float next = (norm >= glow_[idx]) ? norm : glow_[idx] * 0.80f;
        const float cleaned = (next < 0.01f) ? 0.0f : next;
        if (std::abs(cleaned - glow_[idx]) > 0.015f) {
            glow_[idx] = cleaned;
            changed = true;
        }
    }
    if (changed)
        repaint();
}

void HRIRPanel::showSOFAInfo(const juce::String& path, int measurements,
                             int irLength, int sampleRate)
{
    sofaLoaded_ = true;
    const juce::File f(path);
    sofaNameLabel_.setText(f.getFileName(), juce::dontSendNotification);
    sofaMetaLabel_.setText(
        juce::String(measurements) + juce::String::fromUTF8(" pos \xC2\xB7 ") +
        juce::String(irLength) + juce::String::fromUTF8("-tap \xC2\xB7 ") +
        juce::String(sampleRate / 1000) + " kHz",
        juce::dontSendNotification);
    refreshSofaStatusText();
}

void HRIRPanel::showLoading(const juce::String& fileName)
{
    sofaLoaded_ = false;
    sofaNameLabel_.setText(fileName, juce::dontSendNotification);
    sofaMetaLabel_.setText("", juce::dontSendNotification);
    sofaStatusLabel_.setText("Loading SOFA...", juce::dontSendNotification);
    sofaStatusLabel_.setColour(juce::Label::textColourId, juce::Colour(kMuted));
}

void HRIRPanel::showError(const juce::String& msg)
{
    sofaLoaded_ = false;
    sofaStatusLabel_.setText(msg, juce::dontSendNotification);
    sofaStatusLabel_.setColour(juce::Label::textColourId, juce::Colour(kRed));
}

void HRIRPanel::resized()
{
    auto area = getLocalBounds().reduced(12);
    area.removeFromTop(22); // space for card header + DFE / Change SOFA buttons

    browseBtn_.setBounds(getWidth() - 108, 8, 96, 24);
    dfeBtn_.setBounds(getWidth() - 160, 8, 46, 24);

    sofaNameLabel_.setBounds(area.removeFromTop(20));
    sofaMetaLabel_.setBounds(area.removeFromTop(16));
    sofaStatusLabel_.setBounds(area.removeFromTop(16));
    area.removeFromTop(4);

    selectedSpeakerLabel_.setBounds(area.removeFromBottom(18));
}

void HRIRPanel::updateSelectedReadout()
{
    if (selectedSlot_ < 0 || selectedSlot_ >= static_cast<int>(rows_.size())) {
        selectedSpeakerLabel_.setText("Tap a speaker node to inspect angle",
                                      juce::dontSendNotification);
        selectedSpeakerLabel_.setColour(juce::Label::textColourId, juce::Colour(kMuted));
        return;
    }

    const auto& r = rows_[static_cast<size_t>(selectedSlot_)];
    juce::String txt = juce::String(r.tag) + juce::String::fromUTF8(" \xC2\xB7 ") + juce::String(r.name);
    if (r.isLFE)
        txt += " (LPF 125 Hz)";
    else
        txt += " (" + juce::String(static_cast<int>(r.azimuth)) + juce::String::fromUTF8("\xC2\xB0 / ")
             + juce::String(static_cast<int>(r.elevation)) + juce::String::fromUTF8("\xC2\xB0)");
    selectedSpeakerLabel_.setText(txt, juce::dontSendNotification);
    selectedSpeakerLabel_.setColour(juce::Label::textColourId, juce::Colour(kText));
}

void HRIRPanel::mouseDown(const juce::MouseEvent& e)
{
    const auto pos = e.position;
    int hit = -1;
    float bestDist = 18.0f;
    for (int i = 0; i < numChannels_ && i < static_cast<int>(nodeCenters_.size()); ++i) {
        if (i < static_cast<int>(rows_.size()) && !rows_[static_cast<size_t>(i)].isValid)
            continue;
        const float d = pos.getDistanceFrom(nodeCenters_[static_cast<size_t>(i)]);
        if (d < bestDist) {
            bestDist = d;
            hit = i;
        }
    }
    if (hit != selectedSlot_) {
        selectedSlot_ = hit;
        updateSelectedReadout();
        repaint();
    }
}

void HRIRPanel::paint(juce::Graphics& g)
{
    const auto b = getLocalBounds().toFloat();
    g.setColour(juce::Colour(kCardBg));
    g.fillRoundedRectangle(b, 10.0f);
    g.setColour(juce::Colour(kBorder));
    g.drawRoundedRectangle(b.reduced(0.5f), 10.0f, 1.0f);

    g.setColour(juce::Colour(kMuted));
    g.setFont(titleFont_);
    g.drawText(juce::String::fromUTF8("SPATIAL STAGE  \xC2\xB7  ") + layoutLabel(numChannels_, stereoMode_),
               12, 10, getWidth() - 172, 18, juce::Justification::centredLeft);

    const float topY    = 98.0f;
    const float bottomY = static_cast<float>(getHeight()) - 34.0f;
    const float availH  = std::max(56.0f, bottomY - topY);
    const float availW  = static_cast<float>(getWidth()) - 24.0f;
    const float maxR    = std::max(22.0f, std::min(availW, availH) * 0.42f - 10.0f);
    const float earR    = maxR;
    const float topR    = earR * 0.62f;
    const float cx      = b.getCentreX();
    const float cy      = topY + availH * 0.5f;

    // Ear-level and height reference rings
    g.setColour(juce::Colour(0xFF2B3142));
    g.drawEllipse(cx - earR, cy - earR, earR * 2.0f, earR * 2.0f, 1.2f);
    g.drawEllipse(cx - topR, cy - topR, topR * 2.0f, topR * 2.0f, 1.0f);

    // Top-down listener head silhouette + nose direction indicator
    const float headR = std::max(11.0f, earR * 0.18f);
    g.setColour(juce::Colour(0xFF232838));
    g.fillEllipse(cx - headR, cy - headR, headR * 2.0f, headR * 2.0f);
    g.setColour(juce::Colour(0xFF64748B));
    g.drawEllipse(cx - headR, cy - headR, headR * 2.0f, headR * 2.0f, 1.3f);

    juce::Path nose;
    nose.addTriangle(cx - 5.0f, cy - headR + 1.0f,
                     cx,        cy - headR - 7.0f,
                     cx + 5.0f, cy - headR + 1.0f);
    g.setColour(juce::Colour(0xFF94A3B8));
    g.fillPath(nose);

    if (static_cast<int>(nodeCenters_.size()) < numChannels_)
        nodeCenters_.resize(static_cast<size_t>(numChannels_));

    g.setFont(tagFont_);
    const int limit = std::min(numChannels_, static_cast<int>(rows_.size()));
    for (int i = 0; i < limit; ++i) {
        const auto& row = rows_[static_cast<size_t>(i)];
        if (!row.isValid) continue;
        SpeakerInfo info{ static_cast<Channel>(i), row.tag, row.name,
                          { row.azimuth, row.elevation, 1.0f }, row.isLFE };
        const auto pt = projectSpeakerToRadar(info, cx, cy, earR, topR);
        nodeCenters_[static_cast<size_t>(i)] = { pt.x, pt.y };

        const bool dimmed = stereoMode_ && i >= 2;
        const float lvl   = dimmed ? 0.0f : glow_[static_cast<size_t>(i)];
        const float r     = (pt.isHeight ? 8.5f : 10.0f) + lvl * 3.5f;

        const juce::Colour baseCol = pt.isLFE    ? juce::Colour(kLFE)
                                   : pt.isHeight ? juce::Colour(kCyan)
                                                 : juce::Colour(kGreen);
        const float fillAlpha = dimmed ? 0.14f : (0.28f + lvl * 0.65f);

        if (lvl > 0.05f) {
            g.setColour(baseCol.withAlpha(lvl * 0.25f));
            g.fillEllipse(pt.x - r - 4.0f, pt.y - r - 4.0f,
                          (r + 4.0f) * 2.0f, (r + 4.0f) * 2.0f);
        }

        g.setColour(baseCol.withAlpha(fillAlpha));
        g.fillEllipse(pt.x - r, pt.y - r, r * 2.0f, r * 2.0f);

        if (i == selectedSlot_) {
            g.setColour(juce::Colours::white);
            g.drawEllipse(pt.x - r - 1.5f, pt.y - r - 1.5f,
                          (r + 1.5f) * 2.0f, (r + 1.5f) * 2.0f, 1.8f);
        } else {
            g.setColour(baseCol.withAlpha(dimmed ? 0.25f : 0.85f));
            g.drawEllipse(pt.x - r, pt.y - r, r * 2.0f, r * 2.0f, 1.1f);
        }

        g.setColour(juce::Colour(kText).withAlpha(dimmed ? 0.35f : 0.95f));
        g.drawText(row.tag,
                   static_cast<int>(pt.x - 16.0f), static_cast<int>(pt.y - 7.0f),
                   32, 14, juce::Justification::centred, false);
    }
}

void HRIRPanel::openFilePicker()
{
    fileChooser_ = std::make_unique<juce::FileChooser>(
        "Open SOFA HRIR file",
        juce::File::getSpecialLocation(juce::File::userHomeDirectory),
        "*.sofa");
    fileChooser_->launchAsync(
        juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
        [this](const juce::FileChooser& fc) {
            const auto f = fc.getResult();
            if (f.existsAsFile() && onSofaLoaded)
                onSofaLoaded(f);
        });
}

} // namespace hearGOD
