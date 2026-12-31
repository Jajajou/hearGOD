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

bool MainComponent::resolveDfeForSofa(const juce::String& path) const
{
    const auto it = dfeBySofa_.find(path.toStdString());
    if (it != dfeBySofa_.end())
        return it->second;
    return defaultDfeEnabledForSofa(path.toStdString());
}

void MainComponent::loadSOFA(const juce::File& f)
{
    const juce::String path     = f.getFullPathName();
    const juce::String fileName = f.getFileName();
    const AudioConfig  cfg      = processor_.config();
    const int sr                = static_cast<int>(activeSampleRate());
    const bool useDfe           = resolveDfeForSofa(path);
    currentSofaDfe_             = useDfe;
    lastSofaPath_               = path;
    hrirPanel_.setDfeEnabled(useDfe);

    const uint64_t gen = sofaLoadGen_->fetch_add(1, std::memory_order_relaxed) + 1;
    auto genPtr = sofaLoadGen_;
    juce::Component::SafePointer<MainComponent> safeThis(this);
    const ChannelMap chMap = processor_.channelMap();
    const int activeInCh = activeInputChannels_;

    hrirPanel_.showLoading(fileName);
    statusBar_.setText("Loading SOFA...", juce::dontSendNotification);

    std::thread([path, fileName, cfg, sr, useDfe, chMap, activeInCh, gen, genPtr, safeThis]() {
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

        if (useDfe) {
            auto allHrirs = sofaNew->getAllHRIRs();
            DFECompensator dfe;
            dfe.compute(allHrirs, sofaNew->irLength(), 0, sr);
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
        const int measurements = sofaNew->isLoaded()
            ? static_cast<int>(sofaNew->getAllHRIRs().size() / 2) : 0;

        int loaded = 0;
        for (int slot = 0; slot < activeInCh && slot < MAX_CHANNELS; ++slot) {
            const Channel ch = chMap[static_cast<size_t>(slot)];
            if (ch == Channel::INVALID || speakerInfo(ch).isLFE) continue;
            if (sofaNew->getHRIRForChannel(ch)) ++loaded;
        }

        if (genPtr->load(std::memory_order_relaxed) != gen) return;

        juce::MessageManager::callAsync(
            [safeThis, gen, genPtr, path, fileName, sr, useDfe, loaded, measurements,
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

                safeThis->hrirPanel_.setDfeEnabled(useDfe);
                safeThis->hrirPanel_.showSOFAInfo(path, measurements,
                                                 safeThis->sofa_->irLength(), sr);
                safeThis->hrirPanel_.setChannelLayout(latestMap, safeThis->activeInputChannels_);
                safeThis->multiMeter_.setChannelLayout(
                    latestMap, safeThis->stereoEqMode_ ? 2 : safeThis->activeInputChannels_);
                safeThis->statusBar_.setText(
                    "SOFA loaded: " + fileName + "  (" + juce::String(loaded) + " channels, DFE "
                    + (useDfe ? "ON" : "OFF") + ")",
                    juce::dontSendNotification);
                safeThis->lastSofaPath_ = path;
                safeThis->logPanel_.log("SOFA loaded: " + fileName);
                safeThis->logPanel_.log(
                    "  IR length: " + juce::String(safeThis->sofa_->irLength()) +
                    " taps  |  " + juce::String(loaded) + " channels  |  " +
                    juce::String(measurements) + " positions  |  DFE " + (useDfe ? "ON" : "OFF"));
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

    eqPresetA_  = *preset;
    hasPresetA_ = true;
    eqLabelA_   = f.getFileNameWithoutExtension();
    abState_    = ABState::A;
    lastEqPath_ = f.getFullPathName();
    applyActiveABPreset();
    recordEQForCurrentOutputDevice(f);
    statusBar_.setText("EQ loaded: " + f.getFileName(), juce::dontSendNotification);
    logPanel_.log("EQ loaded: " + f.getFileName());
    logPanel_.log("  " + juce::String((int)preset->filters.size()) +
                  " filters  |  preamp " + juce::String(preset->preampDb, 1) + " dB");
}

void MainComponent::applyActiveABPreset()
{
    const float sr = static_cast<float>(activeSampleRate());

    auto makeMatchedChain = [&](const PEQPreset& active, const PEQPreset& other,
                                float& appliedOffsetDb) -> PEQPreset {
        // Compute mid-band loudness offset; only attenuate the louder slot so net peak never exceeds 0 dBFS.
        const float diffDb = computeLoudnessMatchGainDb(other, active, sr);
        appliedOffsetDb = (diffDb < 0.0f) ? diffDb : 0.0f;

        PEQPreset effective = active;
        effective.preampDb += appliedOffsetDb;

        auto eq = std::make_shared<BiquadChain>();
        eq->setFilters(buildCoeffs(effective, sr));
        eq->setPreamp(effective.preampDb);
        processor_.setEQ(std::move(eq));
        return effective;
    };

    const bool hasAny = hasPresetA_ || hasPresetB_;
    if (!hasAny) {
        abState_ = ABState::Bypass;
        abToggleBtn_.setButtonText("Bypass");
        abToggleBtn_.setColour(juce::TextButton::buttonColourId, juce::Colour(0xFF2A2A35));
        abBypassBtn_.setColour(juce::TextButton::buttonColourId, juce::Colour(0xFF2A2A35));
        processor_.setEQ(std::make_shared<BiquadChain>());
        eqGraph_.clearPreset();
        eqStatusLabel_.setText("No EQ preset", juce::dontSendNotification);
        eqStatusLabel_.setColour(juce::Label::textColourId, juce::Colour(0xFF71717A));
        return;
    }

    if (abState_ == ABState::B && !hasPresetB_)
        abState_ = hasPresetA_ ? ABState::A : ABState::Bypass;
    if (abState_ == ABState::A && !hasPresetA_)
        abState_ = hasPresetB_ ? ABState::B : ABState::Bypass;

    const PEQPreset flatBypass{};
    float matchOffsetDb = 0.0f;
    PEQPreset effective;

    if (abState_ == ABState::A) {
        const PEQPreset& peer = hasPresetB_ ? eqPresetB_ : flatBypass;
        effective = makeMatchedChain(eqPresetA_, peer, matchOffsetDb);
        abToggleBtn_.setButtonText("A");
        abToggleBtn_.setColour(juce::TextButton::buttonColourId, juce::Colour(0xFF5A3FA0));
        abBypassBtn_.setColour(juce::TextButton::buttonColourId, juce::Colour(0xFF1C1C23));
        eqGraph_.setPreset(effective, sr);
        juce::String msg = "[A] " + juce::String((int)effective.filters.size()) +
                           " filters, preamp " + juce::String(effective.preampDb, 1) + " dB";
        if (std::abs(matchOffsetDb) > 0.05f)
            msg += " (match " + juce::String(matchOffsetDb, 1) + ")";
        eqStatusLabel_.setText(msg, juce::dontSendNotification);
        eqStatusLabel_.setColour(juce::Label::textColourId, juce::Colour(kGreen));
    } else if (abState_ == ABState::B) {
        const PEQPreset& peer = hasPresetA_ ? eqPresetA_ : flatBypass;
        effective = makeMatchedChain(eqPresetB_, peer, matchOffsetDb);
        abToggleBtn_.setButtonText("B");
        abToggleBtn_.setColour(juce::TextButton::buttonColourId, juce::Colour(0xFF0E7490));
        abBypassBtn_.setColour(juce::TextButton::buttonColourId, juce::Colour(0xFF1C1C23));
        eqGraph_.setPreset(effective, sr);
        juce::String msg = "[B] " + juce::String((int)effective.filters.size()) +
                           " filters, preamp " + juce::String(effective.preampDb, 1) + " dB";
        if (std::abs(matchOffsetDb) > 0.05f)
            msg += " (match " + juce::String(matchOffsetDb, 1) + ")";
        eqStatusLabel_.setText(msg, juce::dontSendNotification);
        eqStatusLabel_.setColour(juce::Label::textColourId, juce::Colour(0xFF22D3EE));
    } else {
        const PEQPreset& ref = hasPresetA_ ? eqPresetA_ : eqPresetB_;
        effective = makeMatchedChain(flatBypass, ref, matchOffsetDb);
        abToggleBtn_.setButtonText("Bypass");
        abToggleBtn_.setColour(juce::TextButton::buttonColourId, juce::Colour(0xFF2A2A35));
        abBypassBtn_.setColour(juce::TextButton::buttonColourId, juce::Colour(0xFF5A3FA0));
        eqGraph_.setPreset(effective, sr);
        eqStatusLabel_.setText(
            "[Bypass] loudness match " + juce::String(matchOffsetDb, 1) + " dB",
            juce::dontSendNotification);
        eqStatusLabel_.setColour(juce::Label::textColourId, juce::Colour(0xFFE4E4E7));
    }
}

void MainComponent::toggleABComparison()
{
    if (!hasPresetA_ && !hasPresetB_) {
        logPanel_.log("A/B: Load an EQ preset first", LogPanel::Level::Warn);
        return;
    }

    if (hasPresetB_)
        abState_ = (abState_ == ABState::A) ? ABState::B : ABState::A;
    else
        abState_ = (abState_ == ABState::A) ? ABState::Bypass : ABState::A;

    applyActiveABPreset();
}

void MainComponent::setABState(ABState state)
{
    abState_ = state;
    applyActiveABPreset();
}

void MainComponent::setABSlot(bool isB)
{
    if (!hasPresetA_ && !hasPresetB_) {
        logPanel_.log("A/B: Load an EQ preset first", LogPanel::Level::Warn);
        return;
    }
    const PEQPreset active = (abState_ == ABState::B && hasPresetB_) ? eqPresetB_ : eqPresetA_;
    const juce::String activeLabel = (abState_ == ABState::B && eqLabelB_.isNotEmpty())
                                         ? eqLabelB_ : eqLabelA_;
    if (isB) {
        eqPresetB_  = active;
        hasPresetB_ = true;
        eqLabelB_   = activeLabel;
        logPanel_.log("A/B: Slot B set (" + eqLabelB_ + ")");
    } else {
        eqPresetA_  = active;
        hasPresetA_ = true;
        eqLabelA_   = activeLabel;
        logPanel_.log("A/B: Slot A set (" + eqLabelA_ + ")");
    }
    applyActiveABPreset();
}

void MainComponent::calculateAutoEQ()
{
    if (currentRawFR_.empty() || currentTarget_.empty()) {
        const juce::String missing =
            (currentRawFR_.empty() && currentTarget_.empty()) ? "Raw FR and Target curve"
            : (currentRawFR_.empty() ? "Raw FR" : "Target curve");
        eqStatusLabel_.setText("Load " + missing + " first", juce::dontSendNotification);
        eqStatusLabel_.setColour(juce::Label::textColourId, juce::Colour(kRed));
        statusBar_.setText("Calc EQ needs " + missing, juce::dontSendNotification);
        logPanel_.log("Calc EQ: missing " + missing, LogPanel::Level::Warn);
        return;
    }

    AutoEQOptions opts;
    opts.sampleRate = static_cast<float>(activeSampleRate());
    if (lastRawFRRig_.isNotEmpty())
        opts.measurementRig = lastRawFRRig_.toStdString();
    else if (lastRawFRPath_.containsIgnoreCase("5128"))
        opts.measurementRig = "Bruel & Kjaer 5128";
    const PEQPreset preset = optimizePEQ(currentRawFR_, currentTarget_, opts);
    if (preset.filters.empty()) {
        eqStatusLabel_.setText("Curves already match (0 filters)", juce::dontSendNotification);
        logPanel_.log("Calc EQ: curves already match (0 filters)");
        return;
    }

    const juce::File rawFile(lastRawFRPath_);
    const juce::File targetFile(lastTargetPath_);
    const juce::String rawBase = rawFile.existsAsFile()
        ? rawFile.getFileNameWithoutExtension() : juce::String("custom");
    const juce::String tgtBase = targetFile.existsAsFile()
        ? targetFile.getFileNameWithoutExtension() : juce::String("target");

    const std::string comment =
        ("Generated by hearGOD AutoEQ: " + rawBase + " -> " + tgtBase).toStdString();
    const std::string text = formatPEQ(preset, comment);

    const juce::File defaultFile = rawFile.existsAsFile()
        ? rawFile.getParentDirectory().getChildFile(rawBase + "_autoeq.txt")
        : juce::File::getSpecialLocation(juce::File::userHomeDirectory).getChildFile("autoeq.txt");

    autoEqSaveChooser_ = std::make_unique<juce::FileChooser>(
        "Save AutoEQ preset", defaultFile, "*.txt");
    juce::Component::SafePointer<MainComponent> safeThis(this);
    autoEqSaveChooser_->launchAsync(
        juce::FileBrowserComponent::saveMode
        | juce::FileBrowserComponent::canSelectFiles
        | juce::FileBrowserComponent::warnAboutOverwriting,
        [safeThis, text](const juce::FileChooser& fc) {
            if (!safeThis) return;
            const auto outFile = fc.getResult();
            if (outFile == juce::File{}) return;
            if (!outFile.replaceWithText(juce::String(text))) {
                safeThis->logPanel_.log("Failed to save AutoEQ: " + outFile.getFileName(),
                                        LogPanel::Level::Error);
                return;
            }
            safeThis->addEQProfile(outFile);
            safeThis->logPanel_.log("AutoEQ saved & loaded: " + outFile.getFileName());
        });
}

std::vector<std::pair<float, float>> MainComponent::parseFRFile(const juce::File& f)
{
    return parseFRText(f.loadFileAsString().toStdString());
}

void MainComponent::loadRawFR(const juce::File& f)
{
    auto pts = parseFRFile(f);
    if (pts.empty()) {
        logPanel_.log("Raw FR: no valid data in " + f.getFileName(), LogPanel::Level::Warn);
        return;
    }
    lastRawFRPath_ = f.getFullPathName();
    lastRawFRRig_  = f.getFullPathName().containsIgnoreCase("5128")
        ? juce::String("Bruel & Kjaer 5128") : juce::String();
    currentRawFR_  = pts;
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
    currentTarget_  = pts;
    eqGraph_.setTargetCurve(std::move(pts));
    logPanel_.log("Target loaded: " + f.getFileName());
    if (props_) {
        props_->setValue("targetPath", lastTargetPath_);
        props_->saveIfNeeded();
    }
}

void MainComponent::ensureAutoEqCatalog()
{
    if (autoEqCatalogScanned_) return;
    autoEqCatalogScanned_ = true;

    const auto exePath = juce::File::getSpecialLocation(juce::File::currentExecutableFile)
                             .getFullPathName().toStdString();
    const auto cwdPath = juce::File::getCurrentWorkingDirectory()
                             .getFullPathName().toStdString();
    const auto homeDir = juce::File::getSpecialLocation(juce::File::userHomeDirectory)
                             .getFullPathName().toStdString();
    const auto envDir  = juce::SystemStats::getEnvironmentVariable("HEARGOD_AUTOEQ_DIR", {})
                             .toStdString();

    const std::filesystem::path root = findAutoEqRoot(exePath, cwdPath, homeDir, envDir);
    if (root.empty()) return;

    std::vector<std::filesystem::path> extraTargets;
    std::error_code ec;
    const std::filesystem::path canonicalRoot = std::filesystem::weakly_canonical(root, ec);
    const std::filesystem::path repoRoot =
        (canonicalRoot.empty() ? root : canonicalRoot).parent_path().parent_path();
    if (std::filesystem::is_directory(repoRoot, ec)) {
        for (std::filesystem::directory_iterator it(repoRoot, ec), end; it != end; it.increment(ec)) {
            if (ec || !it->is_regular_file(ec)) continue;
            const auto p = it->path();
            if (p.extension() == ".txt" && p.filename().string().find("Diamond") != std::string::npos)
                extraTargets.push_back(p);
        }
    }

    autoEqCatalog_ = scanAutoEqDirectory(root, extraTargets);
    logPanel_.log("AutoEq catalog: "
                  + juce::String(static_cast<int>(autoEqCatalog_.brands().size())) + " brands, "
                  + juce::String(static_cast<int>(autoEqCatalog_.totalMeasurements())) + " models");
}

void MainComponent::openRawFRFileChooser()
{
    rawFRFileChooser_ = std::make_unique<juce::FileChooser>(
        "Load headphone frequency response",
        juce::File::getSpecialLocation(juce::File::userHomeDirectory), "*.csv;*.txt");
    rawFRFileChooser_->launchAsync(
        juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
        [this](const juce::FileChooser& fc) {
            const auto f = fc.getResult();
            if (f.existsAsFile()) loadRawFR(f);
        });
}

void MainComponent::openRawFRPicker()
{
    ensureAutoEqCatalog();
    if (autoEqCatalog_.totalMeasurements() == 0) {
        openRawFRFileChooser();
        return;
    }

    juce::Component::SafePointer<MainComponent> safeThis(this);
    auto picker = std::make_unique<AutoEqPicker>(
        autoEqCatalog_,
        lastAutoEqBrand_,
        [safeThis](const juce::File& f, const juce::String& brand) {
            if (!safeThis) return;
            safeThis->lastAutoEqBrand_ = brand;
            safeThis->loadRawFR(f);
        },
        [safeThis] {
            if (!safeThis) return;
            safeThis->openRawFRFileChooser();
        });

    juce::CallOutBox::launchAsynchronously(std::move(picker), rawFRBtn_.getBounds(), this);
}

void MainComponent::openTargetFileChooser()
{
    targetFileChooser_ = std::make_unique<juce::FileChooser>(
        "Load target curve",
        juce::File::getSpecialLocation(juce::File::userHomeDirectory), "*.csv;*.txt");
    targetFileChooser_->launchAsync(
        juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
        [this](const juce::FileChooser& fc) {
            const auto f = fc.getResult();
            if (f.existsAsFile()) loadTargetCurve(f);
        });
}

void MainComponent::openTargetPicker()
{
    ensureAutoEqCatalog();
    const auto& targets = autoEqCatalog_.targets();
    if (targets.empty()) {
        openTargetFileChooser();
        return;
    }

    juce::PopupMenu menu;
    menu.addSectionHeader("Recommended Targets");
    for (int i = 0; i < static_cast<int>(targets.size()); ++i) {
        const auto& t = targets[static_cast<size_t>(i)];
        if (!t.isRecommended) continue;
        const bool active = (lastTargetPath_ == juce::String(t.path));
        menu.addItem(100 + i, t.name, true, active);
    }

    juce::PopupMenu allSub;
    for (int i = 0; i < static_cast<int>(targets.size()); ++i) {
        const auto& t = targets[static_cast<size_t>(i)];
        const bool active = (lastTargetPath_ == juce::String(t.path));
        allSub.addItem(100 + i, t.name, true, active);
    }
    menu.addSubMenu("All Targets (" + juce::String(static_cast<int>(targets.size())) + ")", allSub);
    menu.addSeparator();
    menu.addItem(1, "Browse File...");

    juce::Component::SafePointer<MainComponent> safeThis(this);
    menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&targetCurveBtn_),
                       [safeThis](int id) {
                           if (!safeThis || id == 0) return;
                           if (id == 1) {
                               safeThis->openTargetFileChooser();
                               return;
                           }
                           const int idx = id - 100;
                           const auto& tgts = safeThis->autoEqCatalog_.targets();
                           if (idx >= 0 && idx < static_cast<int>(tgts.size())) {
                               const juce::File f(tgts[static_cast<size_t>(idx)].path);
                               if (f.existsAsFile()) safeThis->loadTargetCurve(f);
                           }
                       });
}

} // namespace hearGOD
