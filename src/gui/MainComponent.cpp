#include "MainComponent.h"
#include "WindowVisibility.h"
#include <algorithm>
#include <cmath>

namespace hearGOD {

static constexpr uint32_t kBg      = 0xFF0B0C0F;
static constexpr uint32_t kSurface = 0xFF13151B;
static constexpr uint32_t kCard    = 0xFF1A1D26;
static constexpr uint32_t kBorder  = 0xFF272B38;
static constexpr uint32_t kAccent  = 0xFF6D4AFF;
static constexpr uint32_t kText    = 0xFFF1F5F9;
static constexpr uint32_t kMuted   = 0xFF8A94A6;
static constexpr uint32_t kGreen   = 0xFF22C55E;
static constexpr uint32_t kRed     = 0xFFEF4444;

MainComponent::MainComponent()
    : processor_(AudioConfig{})
{
    propsOptions_.applicationName     = "hearGOD";
    propsOptions_.filenameSuffix      = ".xml";
    propsOptions_.osxLibrarySubFolder = "Application Support";
    props_ = std::make_unique<juce::PropertiesFile>(propsOptions_);

    setSize(1100, 680);
    setWantsKeyboardFocus(true);
    processor_.onSampleRateChanged = [this](double sr) { handleSampleRateChanged(sr); };
    setupDeviceManager();
    setupControls();
    restoreState();
    startTimerHz(30);
}

MainComponent::~MainComponent()
{
    stopTimer();
    sofaLoadGen_->fetch_add(1, std::memory_order_relaxed);
    processor_.onSampleRateChanged = nullptr;
    deviceManager_.removeChangeListener(this);
    deviceManager_.removeAudioCallback(&processor_);
    restoreSystemOutputOnQuit();
    saveState();
}

void MainComponent::logMessage(const juce::String& msg, LogPanel::Level lvl)
{
    logPanel_.log(msg, lvl);
}

void MainComponent::timerCallback()
{
    processor_.pruneRetired();
    const auto& m = processor_.metrics();

    xrunTracker_.updateDeviceXruns(deviceManager_.getXRunCount());
    const int procXruns = m.xrunCount.load(std::memory_order_relaxed);
    const int xruns = xrunTracker_.totalXruns(procXruns);
    if (xruns > lastXruns_) {
        logPanel_.log("Xrun detected (total: " + juce::String(xruns) + ")",
                      LogPanel::Level::Warn);
        lastXruns_ = xruns;
    }

    if (trackingCtl_)
        trackingCtl_->update();

    if (isWindowOccluded(this)) {
        eqGraph_.drainStaleSamples();
        return;
    }

    for (int i = 0; i < MAX_CHANNELS; ++i) {
        const float pk = m.inputPeak[static_cast<size_t>(i)].load(std::memory_order_relaxed);
        multiMeter_.setInputPeak(i, pk);
        hrirPanel_.setInputPeak(i, pk);
    }

    multiMeter_.setBinauralPeak(
        m.binauralPeakL.load(std::memory_order_relaxed),
        m.binauralPeakR.load(std::memory_order_relaxed));
    multiMeter_.tick();
    hrirPanel_.tickPeaks();

    eqGraph_.updateSpectrumIfReady();

    if (xruns != lastDisplayedXruns_) {
        xrunLabel_.setText("Xruns: " + juce::String(xruns), juce::dontSendNotification);
        xrunLabel_.setColour(juce::Label::textColourId,
                             juce::Colour(xruns == 0 ? kGreen : kRed));
        lastDisplayedXruns_ = xruns;
    }

    if (auto* dev = deviceManager_.getCurrentAudioDevice()) {
        const double sr     = dev->getCurrentSampleRate();
        const int    frames = processor_.config().bufferFrames;
        if (std::abs(sr - lastDisplayedSr_) > 0.1 || frames != lastDisplayedFrames_) {
            const double latMs = sr > 0.0 ? (frames / sr) * 1000.0 : 0.0;
            latencyLabel_.setText(juce::String(latMs, 1) + juce::String::fromUTF8(" ms \xC2\xB7 ")
                                  + juce::String(frames) + juce::String::fromUTF8(" f \xC2\xB7 ")
                                  + juce::String(static_cast<int>(sr)) + " Hz",
                                  juce::dontSendNotification);
            lastDisplayedSr_     = sr;
            lastDisplayedFrames_ = frames;
        }
    }

    if (trackingCtl_) {
        juce::String htText;
        if (headTracker_.isReceiving()) {
            const auto p = headTracker_.getPose();
            htText = juce::String::formatted("Y%.0f P%.0f", p.yaw, p.pitch);
        } else if (headTracker_.isRunning()) {
            htText = "No Signal";
        } else {
            lastHeadTrackText_.clear();
        }
        if (htText.isNotEmpty() && htText != lastHeadTrackText_) {
            headTrackBtn_.setButtonText(htText);
            lastHeadTrackText_ = htText;
        }
    }
}

void MainComponent::resetXruns()
{
    xrunTracker_.updateDeviceXruns(deviceManager_.getXRunCount());
    xrunTracker_.reset();
    processor_.resetXruns();
    lastXruns_ = 0;
    lastDisplayedXruns_ = 0;
    xrunLabel_.setText("Xruns: 0", juce::dontSendNotification);
    xrunLabel_.setColour(juce::Label::textColourId, juce::Colour(kGreen));
    logPanel_.log("Xrun counter reset");
}

void MainComponent::mouseUp(const juce::MouseEvent& event)
{
    if (event.eventComponent == &xrunLabel_
        && event.mouseWasClicked()
        && !event.mods.isPopupMenu())
    {
        resetXruns();
    }
}

void MainComponent::resized()
{
    auto area = getLocalBounds();
    const int W = area.getWidth();

    // ── Header: Logo | Hero Daily Controls | Master Gain ─────────────────
    auto header = area.removeFromTop(kHeaderH);
    const int logoW = (W < 840) ? 132 : 168;
    const int gainAreaW = (W < 840) ? 160 : 210;

    auto headerWork = header;
    headerWork.removeFromLeft(logoW);
    auto gainBox = headerWork.removeFromRight(gainAreaW).reduced(10, 14);
    masterGainValueLabel_.setBounds(gainBox.removeFromRight(56));
    masterGainSlider_.setBounds(gainBox);

    heroDeckBounds_ = headerWork.reduced(6, 10);
    auto hero = heroDeckBounds_.reduced(6, 4);
    const int calcW = (W < 840) ? 68 : 82;
    const int abW   = (W < 840) ? 54 : 68;
    const int modeW = (W < 840) ? 84 : 104;
    calcEqBtn_.setBounds(hero.removeFromRight(calcW));
    hero.removeFromRight(6);
    abToggleBtn_.setBounds(hero.removeFromRight(abW));
    hero.removeFromRight(6);
    modeBtn_.setBounds(hero.removeFromRight(modeW));
    hero.removeFromRight(8);
    eqProfileCombo_.setBounds(hero);

    // ── Log & Status bar ─────────────────────────────────────────────────
    if (logVisible_)
        logPanel_.setBounds(area.removeFromBottom(160));

    auto statusArea = area.removeFromBottom(kStatusH);
    statusBar_.setBounds(statusArea.reduced(14, 4));

    // ── Focus Deck Body: Main Graph Stage (Left) + Side Deck (Right) ─────
    const int sideW = std::clamp(W * 30 / 100, 260, 336);
    auto sideDeck   = area.removeFromRight(sideW).reduced(10, 10);
    auto stage      = area.reduced(12, 10);

    // Left Stage: Secondary rows + large EQ graph
    auto secRow1 = stage.removeFromTop(28);
    const int smallBtnW = 28;
    eqSaveProfileBtn_.setBounds(secRow1.removeFromRight(48));
    secRow1.removeFromRight(4);
    eqRemoveProfileBtn_.setBounds(secRow1.removeFromRight(smallBtnW));
    secRow1.removeFromRight(3);
    eqAddProfileBtn_.setBounds(secRow1.removeFromRight(smallBtnW));
    secRow1.removeFromRight(6);
    eqBrowseBtn_.setBounds(secRow1.removeFromRight(78));
    secRow1.removeFromRight(4);
    targetCurveBtn_.setBounds(secRow1.removeFromRight(68));
    secRow1.removeFromRight(4);
    rawFRBtn_.setBounds(secRow1.removeFromRight(72));
    secRow1.removeFromRight(8);
    eqStatusLabel_.setBounds(secRow1);

    stage.removeFromTop(5);
    auto secRow2 = stage.removeFromTop(24);
    rawFROffsetLabel_.setBounds(secRow2.removeFromRight(58));
    rawFROffsetSlider_.setBounds(secRow2.removeFromRight(92));
    secRow2.removeFromRight(8);
    normFreqCombo_.setBounds(secRow2.removeFromRight(104));
    secRow2.removeFromRight(8);
    abSetABtn_.setBounds(secRow2.removeFromLeft(50));
    secRow2.removeFromLeft(4);
    abSetBBtn_.setBounds(secRow2.removeFromLeft(50));
    secRow2.removeFromLeft(4);
    abBypassBtn_.setBounds(secRow2.removeFromLeft(62));

    stage.removeFromTop(6);
    eqGraph_.setBounds(stage);

    // Right Side Deck: Devices card -> Spatial Radar card -> Output card -> Quick options
    devicesCardBounds_ = sideDeck.removeFromTop(74);
    {
        auto dc = devicesCardBounds_.reduced(10, 8);
        dc.removeFromTop(14); // card title
        auto inRow = dc.removeFromTop(22);
        inDevLabel_.setBounds(inRow.removeFromLeft(30));
        inputDeviceCombo_.setBounds(inRow);
        dc.removeFromTop(4);
        auto outRow = dc.removeFromTop(22);
        outDevLabel_.setBounds(outRow.removeFromLeft(30));
        outputDeviceCombo_.setBounds(outRow);
    }

    sideDeck.removeFromTop(8);
    quickCardBounds_ = sideDeck.removeFromBottom(56);
    {
        auto qc = quickCardBounds_.reduced(10, 6);
        qc.removeFromTop(16); // title
        auto btnRow = qc;
        const int btnGap = 6;
        const int btnW = (btnRow.getWidth() - btnGap * 3) / 4;
        swapLRBtn_.setBounds(btnRow.removeFromLeft(btnW));
        btnRow.removeFromLeft(btnGap);
        detailMetersBtn_.setBounds(btnRow.removeFromLeft(btnW));
        btnRow.removeFromLeft(btnGap);
        logToggleBtn_.setBounds(btnRow.removeFromLeft(btnW));
        btnRow.removeFromLeft(btnGap);
        headTrackBtn_.setBounds(btnRow);
    }

    sideDeck.removeFromBottom(8);
    const int meterH = show16chMeters_ ? std::min(340, std::max(210, sideDeck.getHeight() - 150)) : 84;
    meterCardBounds_ = sideDeck.removeFromBottom(meterH);
    {
        auto mc = meterCardBounds_.reduced(10, 8);
        auto diag = mc.removeFromBottom(18);
        xrunLabel_.setBounds(diag.removeFromLeft(76));
        latencyLabel_.setBounds(diag);
        mc.removeFromBottom(4);
        multiMeter_.setBounds(mc);
    }

    sideDeck.removeFromBottom(8);
    hrirPanel_.setBounds(sideDeck);
}

bool MainComponent::keyPressed(const juce::KeyPress& key)
{
    const auto ch = key.getTextCharacter();
    if (ch == 'b' || ch == 'B') {
        toggleABComparison();
        return true;
    }
    return false;
}

void MainComponent::paint(juce::Graphics& g)
{
    g.fillAll(juce::Colour(kBg));

    const int W = getWidth();
    const int H = getHeight();

    // Header surface
    g.setColour(juce::Colour(kSurface));
    g.fillRect(0, 0, W, kHeaderH);
    g.setColour(juce::Colour(kBorder));
    g.drawHorizontalLine(kHeaderH - 1, 0.0f, static_cast<float>(W));

    // Brand badge + title + version
    {
        const juce::Rectangle<float> badge(14.0f, 15.0f, 32.0f, 32.0f);
        juce::ColourGradient grad(juce::Colour(0xFFA78BFA), badge.getTopLeft(),
                                  juce::Colour(0xFF5B21B6), badge.getBottomRight(), false);
        g.setGradientFill(grad);
        g.fillRoundedRectangle(badge, 8.0f);

        g.setColour(juce::Colour(kText));
        g.setFont(juce::Font(juce::FontOptions{}.withHeight(14.0f).withStyle("Bold")));
        g.drawText("hG", badge.toNearestInt(), juce::Justification::centred, false);

        g.setFont(juce::Font(juce::FontOptions{}.withHeight(15.5f).withStyle("Bold")));
        g.drawText("hearGOD", 54, 13, 86, 20, juce::Justification::centredLeft, false);

        g.setColour(juce::Colour(kMuted));
        g.setFont(juce::Font(juce::FontOptions{}.withHeight(11.5f)));
        g.drawText(juce::String("v") + JUCE_APPLICATION_VERSION_STRING,
                   54, 32, 76, 16, juce::Justification::centredLeft, false);
    }

    // Hero pill card
    if (!heroDeckBounds_.isEmpty()) {
        g.setColour(juce::Colour(kCard));
        g.fillRoundedRectangle(heroDeckBounds_.toFloat(), 10.0f);
        g.setColour(juce::Colour(kBorder));
        g.drawRoundedRectangle(heroDeckBounds_.toFloat().reduced(0.5f), 10.0f, 1.0f);
    }

    // Side deck background + cards
    const int sideW = std::clamp(W * 30 / 100, 260, 336);
    const int splitX = W - sideW - 10;
    g.setColour(juce::Colour(kSurface));
    g.fillRect(splitX, kHeaderH, W - splitX, H - kHeaderH - kStatusH);
    g.setColour(juce::Colour(kBorder));
    g.drawVerticalLine(splitX, static_cast<float>(kHeaderH), static_cast<float>(H - kStatusH));

    auto drawCard = [&](const juce::Rectangle<int>& r, const char* title) {
        if (r.isEmpty()) return;
        const auto rf = r.toFloat();
        g.setColour(juce::Colour(kCard));
        g.fillRoundedRectangle(rf, 10.0f);
        g.setColour(juce::Colour(kBorder));
        g.drawRoundedRectangle(rf.reduced(0.5f), 10.0f, 1.0f);
        if (title) {
            g.setColour(juce::Colour(kMuted));
            g.setFont(juce::Font(juce::FontOptions{}.withHeight(11.0f).withStyle("Bold")));
            g.drawText(title, r.getX() + 10, r.getY() + 6, r.getWidth() - 20, 14,
                       juce::Justification::centredLeft, false);
        }
    };

    drawCard(devicesCardBounds_, "AUDIO DEVICES");
    drawCard(meterCardBounds_,   nullptr);
    drawCard(quickCardBounds_,   "QUICK OPTIONS");

    // Status bar
    g.setColour(juce::Colour(kSurface));
    g.fillRect(0, H - kStatusH, W, kStatusH);
    g.setColour(juce::Colour(kBorder));
    g.drawHorizontalLine(H - kStatusH, 0.0f, static_cast<float>(W));
}

} // namespace hearGOD
