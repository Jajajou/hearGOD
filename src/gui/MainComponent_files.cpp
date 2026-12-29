#include "MainComponent.h"
#include <cmath>
#include <thread>

namespace hearGOD {

static constexpr uint32_t kGreen = 0xFF22C55E;
static constexpr uint32_t kRed   = 0xFFEF4444;

double MainComponent::activeSampleRate() const noexcept
{
    if (auto* dev = deviceManager_.getCurrentAudioDevice()) {
        const double sr = dev->getCurrentSampleRate();
        if (sr > 0.0) return sr;
    }
    const double procSr = processor_.currentSampleRate();
    return (procSr > 0.0) ? procSr : 48000.0;
}

void MainComponent::handleSampleRateChanged(double newSampleRate)
{
    if (newSampleRate <= 0.0) return;

    logPanel_.log("Sample rate changed -> " + juce::String(static_cast<int>(newSampleRate)) + " Hz");

    if (lastSofaPath_.isNotEmpty()) {
        const juce::File f(lastSofaPath_);
        if (f.existsAsFile())
            loadSOFA(f);
    } else {
        const AudioConfig& cfg = processor_.config();
        auto engine = std::make_shared<NUOLSEngine>(
            cfg.bufferFrames, 4, static_cast<int>(newSampleRate));
        engine->setMasterGainDb(cfg.masterGainDb);
        engine->setLfeGainDb(cfg.lfeGainDb);
        processor_.setEngine(std::move(engine));
    }

    if (lastEqPath_.isNotEmpty()) {
        const juce::File f(lastEqPath_);
        if (f.existsAsFile())
            loadEQ(f);
    }
}

void MainComponent::loadSOFA(const juce::File& f)
{
    const juce::String path     = f.getFullPathName();
    const juce::String fileName = f.getFileName();
    const AudioConfig  cfg      = processor_.config();
    const int sr                = static_cast<int>(activeSampleRate());

    const uint64_t gen = sofaLoadGen_->fetch_add(1, std::memory_order_relaxed) + 1;
    auto genPtr = sofaLoadGen_;
    juce::Component::SafePointer<MainComponent> safeThis(this);
    const ChannelMap chMap = processor_.channelMap();
    const int activeInCh = activeInputChannels_;

    hrirPanel_.showLoading(fileName);
    statusBar_.setText("Loading SOFA...", juce::dontSendNotification);

    std::thread([path, fileName, cfg, sr, chMap, activeInCh, gen, genPtr, safeThis]() {
        if (genPtr->load(std::memory_order_relaxed) != gen) return;

        auto sofaNew = std::make_shared<SOFALoader>();
        if (!sofaNew->load(path.toStdString(), sr)) {
            if (genPtr->load(std::memory_order_relaxed) != gen) return;
            juce::MessageManager::callAsync([safeThis, gen, genPtr, fileName]() {
                if (!safeThis || genPtr->load(std::memory_order_relaxed) != gen) return;
                safeThis->hrirPanel_.showError("Failed to load SOFA");
                safeThis->statusBar_.setText("Failed to load SOFA: " + fileName,
                                           juce::dontSendNotification);
                safeThis->logPanel_.log("SOFA load failed: " + fileName,
                                        LogPanel::Level::Error);
            });
            return;
        }

        if (genPtr->load(std::memory_order_relaxed) != gen) return;

        // Long BRIRs need enough partitions or the tail is silently truncated.
        const int numPartitions = std::max(1,
            (sofaNew->irLength() + cfg.bufferFrames - 1) / cfg.bufferFrames);
        auto engine = std::make_shared<NUOLSEngine>(cfg.bufferFrames, numPartitions, sr);
        engine->setMasterGainDb(cfg.masterGainDb);
        engine->setLfeGainDb(cfg.lfeGainDb);
        engine->setChannelMap(chMap);

        for (const auto& info : SPEAKER_TABLE) {
            if (info.isLFE) continue;
            auto hrir = sofaNew->getHRIRForChannel(info.channel);
            if (!hrir) continue;
            engine->loadHRIR(info.channel, hrir->left.data(), hrir->right.data(), hrir->irLength);
        }

        auto allHrirs = sofaNew->getAllHRIRs();
        const int measurements = static_cast<int>(allHrirs.size() / 2);
        {
            DFECompensator dfe;
            dfe.compute(allHrirs, sofaNew->irLength());
            if (genPtr->load(std::memory_order_relaxed) != gen) return;
            if (dfe.isReady()) {
                for (const auto& info : SPEAKER_TABLE) {
                    if (info.isLFE) continue;
                    auto hrir = sofaNew->getHRIRForChannel(info.channel);
                    if (!hrir) continue;
                    auto compL = dfe.apply(hrir->left.data(),  hrir->irLength);
                    auto compR = dfe.apply(hrir->right.data(), hrir->irLength);
                    engine->loadHRIR(info.channel, compL.data(), compR.data(), hrir->irLength);
                }
            }
        }

        int loaded = 0;
        for (int slot = 0; slot < activeInCh && slot < MAX_CHANNELS; ++slot) {
            const Channel ch = chMap[static_cast<size_t>(slot)];
            if (ch == Channel::INVALID || speakerInfo(ch).isLFE) continue;
            if (sofaNew->getHRIRForChannel(ch)) ++loaded;
        }

        if (genPtr->load(std::memory_order_relaxed) != gen) return;

        juce::MessageManager::callAsync(
            [safeThis, gen, genPtr, path, fileName, sr, loaded, measurements,
             sofaNew = std::move(sofaNew), engine = std::move(engine)]() mutable {
                if (!safeThis || genPtr->load(std::memory_order_relaxed) != gen) return;

                safeThis->trackingCtl_.reset();       // rebuild below — engine/sofa are being replaced
                safeThis->sofa_ = std::move(sofaNew);
                const auto& latestCfg = safeThis->processor_.config();
                const ChannelMap latestMap = safeThis->processor_.channelMap();
                engine->setMasterGainDb(latestCfg.masterGainDb);
                engine->setLfeGainDb(latestCfg.lfeGainDb);
                engine->setChannelMap(latestMap);
                safeThis->trackingCtl_ = std::make_unique<TrackingController>(
                    safeThis->headTracker_, *safeThis->sofa_, engine);
                safeThis->processor_.setEngine(std::move(engine));

                safeThis->hrirPanel_.showSOFAInfo(path, measurements,
                                                 safeThis->sofa_->irLength(), sr);
                safeThis->hrirPanel_.setChannelLayout(latestMap, safeThis->activeInputChannels_);
                safeThis->multiMeter_.setChannelLayout(
                    latestMap, safeThis->stereoEqMode_ ? 2 : safeThis->activeInputChannels_);
                safeThis->statusBar_.setText(
                    "SOFA loaded: " + fileName + "  (" + juce::String(loaded) + " channels)",
                    juce::dontSendNotification);
                safeThis->lastSofaPath_ = path;
                safeThis->logPanel_.log("SOFA loaded: " + fileName);
                safeThis->logPanel_.log(
                    "  IR length: " + juce::String(safeThis->sofa_->irLength()) +
                    " taps  |  " + juce::String(loaded) + " channels  |  " +
                    juce::String(measurements) + " positions");
            });
    }).detach();
}

void MainComponent::loadEQ(const juce::File& f)
{
    const float sr = static_cast<float>(activeSampleRate());
    auto preset = parsePEQ(f.getFullPathName().toStdString(), sr);
    if (!preset) {
        eqStatusLabel_.setText("EQ parse error", juce::dontSendNotification);
        eqStatusLabel_.setColour(juce::Label::textColourId, juce::Colour(kRed));
        logPanel_.log("EQ parse failed: " + f.getFileName(), LogPanel::Level::Error);
        return;
    }

    auto eq = std::make_shared<BiquadChain>();
    eq->setFilters(buildCoeffs(*preset, static_cast<float>(sr)));
    eq->setPreamp(preset->preampDb);
    processor_.setEQ(std::move(eq));

    eqGraph_.setPreset(*preset, static_cast<float>(sr));
    eqStatusLabel_.setText(
        juce::String((int)preset->filters.size()) + " filters, preamp " +
        juce::String(preset->preampDb, 1) + " dB",
        juce::dontSendNotification);
    eqStatusLabel_.setColour(juce::Label::textColourId, juce::Colour(kGreen));
    lastEqPath_ = f.getFullPathName();
    recordEQForCurrentOutputDevice(f);
    statusBar_.setText("EQ loaded: " + f.getFileName(), juce::dontSendNotification);
    logPanel_.log("EQ loaded: " + f.getFileName());
    logPanel_.log("  " + juce::String((int)preset->filters.size()) +
                  " filters  |  preamp " + juce::String(preset->preampDb, 1) + " dB");
}

std::vector<std::pair<float, float>> MainComponent::parseFRFile(const juce::File& f)
{
    juce::StringArray lines;
    f.readLines(lines);

    std::vector<std::pair<float, float>> points;
    for (const auto& line : lines) {
        const auto trimmed = line.trim();
        if (trimmed.isEmpty() || trimmed.startsWith("#")) continue;
        // Skip header lines that start with letters (e.g. "Frequency,SPL")
        if (trimmed[0] >= 'A' && trimmed[0] <= 'z') continue;
        const auto parts = juce::StringArray::fromTokens(
            trimmed.replaceCharacter(',', ' '), " \t", "");
        if (parts.size() >= 2) {
            const float freq = parts[0].getFloatValue();
            const float db   = parts[1].getFloatValue();
            if (freq > 0.0f)
                points.emplace_back(freq, db);
        }
    }
    return points;
}

void MainComponent::loadRawFR(const juce::File& f)
{
    auto pts = parseFRFile(f);
    if (pts.empty()) {
        logPanel_.log("Raw FR: no valid data in " + f.getFileName(), LogPanel::Level::Warn);
        return;
    }
    lastRawFRPath_ = f.getFullPathName();
    eqGraph_.setRawFR(std::move(pts));
    logPanel_.log("Raw FR loaded: " + f.getFileName());
    if (props_) {
        props_->setValue("rawFRPath", lastRawFRPath_);
        props_->saveIfNeeded();
    }
}

void MainComponent::loadTargetCurve(const juce::File& f)
{
    auto pts = parseFRFile(f);
    if (pts.empty()) {
        logPanel_.log("Target curve: no valid data in " + f.getFileName(),
                      LogPanel::Level::Warn);
        return;
    }
    lastTargetPath_ = f.getFullPathName();
    eqGraph_.setTargetCurve(std::move(pts));
    logPanel_.log("Target loaded: " + f.getFileName());
    if (props_) {
        props_->setValue("targetPath", lastTargetPath_);
        props_->saveIfNeeded();
    }
}

} // namespace hearGOD
