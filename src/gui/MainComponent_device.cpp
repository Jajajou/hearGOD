#include "MainComponent.h"
#include <algorithm>
#include <cmath>

namespace hearGOD {

static void selectComboByText(juce::ComboBox& combo, const juce::String& text)
{
    if (text.isEmpty()) {
        combo.setSelectedId(0, juce::dontSendNotification);
        return;
    }
    for (int i = 1; i <= combo.getNumItems(); ++i) {
        if (combo.getItemText(i - 1) == text) {
            combo.setSelectedId(i, juce::dontSendNotification);
            return;
        }
    }
}

static void resolveActiveDeviceNames(juce::AudioDeviceManager& dm,
                                     juce::String& outInName,
                                     juce::String& outOutName)
{
    juce::AudioDeviceManager::AudioDeviceSetup setup;
    dm.getAudioDeviceSetup(setup);
    outInName  = setup.inputDeviceName.trim();
    outOutName = setup.outputDeviceName.trim();

    if (auto* type = dm.getCurrentDeviceTypeObject()) {
        if (outInName.isEmpty() && setup.inputChannels.countNumberOfSetBits() > 0) {
            const auto inNames = type->getDeviceNames(true);
            const int defIdx   = type->getDefaultDeviceIndex(true);
            if (defIdx >= 0 && defIdx < inNames.size())
                outInName = inNames[defIdx].trim();
        }
        if (outOutName.isEmpty() && setup.outputChannels.countNumberOfSetBits() > 0) {
            const auto outNames = type->getDeviceNames(false);
            const int defIdx    = type->getDefaultDeviceIndex(false);
            if (defIdx >= 0 && defIdx < outNames.size())
                outOutName = outNames[defIdx].trim();
        }
    }
}

void MainComponent::setupDeviceManager()
{
    juce::AudioDeviceManager::AudioDeviceSetup setup;
    // No SR hint — let JUCE negotiate native device SR.
    setup.bufferSize    = BUFFER_FRAMES;
    setup.inputChannels = (juce::BigInteger(1) << 16) - 1; // bits 0-15
    setup.outputChannels = 3;

    const juce::String err = deviceManager_.initialise(16, 2, nullptr, true, {}, &setup);
    if (err.isNotEmpty())
        juce::Logger::writeToLog("AudioDeviceManager init: " + err);

    juce::String resolvedIn, resolvedOut;
    resolveActiveDeviceNames(deviceManager_, resolvedIn, resolvedOut);
    processor_.setConfiguredDeviceNames(resolvedIn, resolvedOut);

    // Ear safety: never leave setup configured with input == output (loopback).
    deviceManager_.getAudioDeviceSetup(setup);
    auto* dev = deviceManager_.getCurrentAudioDevice();
    if (HearGodAudioProcessor::isLoopbackDevice(dev, resolvedIn, resolvedOut))
    {
        processor_.setLoopbackBlocked(true);

        // Try to keep input device and pick a distinct output device.
        if (auto* type = deviceManager_.getCurrentDeviceTypeObject()) {
            const auto outNames = type->getDeviceNames(false);
            juce::String altOut;
            for (const auto& candidate : outNames) {
                if (!isSameAudioDeviceName(resolvedIn.toStdString(),
                                           candidate.toStdString())) {
                    altOut = candidate;
                    break;
                }
            }
            if (altOut.isNotEmpty()) {
                setup.outputDeviceName = altOut;
            } else {
                setup.inputDeviceName = {};
                setup.useDefaultInputChannels = false;
                setup.inputChannels.clear();
            }
            resolveActiveDeviceNames(deviceManager_, resolvedIn, resolvedOut);
            processor_.setConfiguredDeviceNames(setup.inputDeviceName, setup.outputDeviceName);
            deviceManager_.setAudioDeviceSetup(setup, true);
        }

        resolveActiveDeviceNames(deviceManager_, resolvedIn, resolvedOut);
        processor_.setConfiguredDeviceNames(resolvedIn, resolvedOut);
        const bool stillSame = HearGodAudioProcessor::isLoopbackDevice(
            deviceManager_.getCurrentAudioDevice(), resolvedIn, resolvedOut);
        processor_.setLoopbackBlocked(stillSame);
        if (stillSame) {
            logPanel_.log("BLOCKED loopback device configuration at startup", LogPanel::Level::Error);
            statusBar_.setText("BLOCKED: Input and output cannot be the same device",
                               juce::dontSendNotification);
        }
    } else {
        processor_.setLoopbackBlocked(false);
    }

    deviceManager_.addAudioCallback(&processor_);
    deviceManager_.addChangeListener(this);
    refreshInputChannelLayout();
}

void MainComponent::populateDeviceCombos()
{
    const auto* type = deviceManager_.getCurrentDeviceTypeObject();
    if (!type) return;

    inputDeviceCombo_.clear(juce::dontSendNotification);
    outputDeviceCombo_.clear(juce::dontSendNotification);

    const auto inNames  = type->getDeviceNames(true);
    const auto outNames = type->getDeviceNames(false);

    for (int i = 0; i < inNames.size(); ++i)
        inputDeviceCombo_.addItem(inNames[i], i + 1);
    for (int i = 0; i < outNames.size(); ++i)
        outputDeviceCombo_.addItem(outNames[i], i + 1);

    juce::AudioDeviceManager::AudioDeviceSetup setup;
    deviceManager_.getAudioDeviceSetup(setup);

    if (setup.inputDeviceName.isNotEmpty())
        selectComboByText(inputDeviceCombo_, setup.inputDeviceName);
    if (setup.outputDeviceName.isNotEmpty())
        selectComboByText(outputDeviceCombo_, setup.outputDeviceName);

    if (setup.inputDeviceName.isEmpty() || setup.outputDeviceName.isEmpty()) {
        if (auto* dev = deviceManager_.getCurrentAudioDevice()) {
            const auto name = dev->getName();
            if (setup.inputDeviceName.isEmpty())
                selectComboByText(inputDeviceCombo_, name);
            if (setup.outputDeviceName.isEmpty())
                selectComboByText(outputDeviceCombo_, name);
        }
    }
}

void MainComponent::applyDeviceSelection()
{
    const auto* type = deviceManager_.getCurrentDeviceTypeObject();
    if (!type) return;

    const int inIdx  = inputDeviceCombo_.getSelectedId()  - 1;
    const int outIdx = outputDeviceCombo_.getSelectedId() - 1;

    const auto inNames  = type->getDeviceNames(true);
    const auto outNames = type->getDeviceNames(false);

    juce::AudioDeviceManager::AudioDeviceSetup setup;
    deviceManager_.getAudioDeviceSetup(setup);

    const juce::String prevIn  = setup.inputDeviceName;
    const juce::String prevOut = setup.outputDeviceName;

    const juce::String targetIn  = (inIdx  >= 0 && inIdx  < inNames.size())  ? inNames[inIdx]   : prevIn;
    const juce::String targetOut = (outIdx >= 0 && outIdx < outNames.size()) ? outNames[outIdx] : prevOut;

    if (isSameAudioDeviceName(targetIn.toStdString(), targetOut.toStdString())) {
        // Reject loopback selection and revert combos to last safe setup.
        selectComboByText(inputDeviceCombo_,  prevIn);
        selectComboByText(outputDeviceCombo_, prevOut);

        const bool prevLoopback = isSameAudioDeviceName(prevIn.toStdString(), prevOut.toStdString())
                               || HearGodAudioProcessor::isLoopbackDevice(deviceManager_.getCurrentAudioDevice());
        processor_.setLoopbackBlocked(prevLoopback);

        const juce::String msg = "BLOCKED: Input and output cannot be the same device (" + targetIn + ")";
        statusBar_.setText(msg, juce::dontSendNotification);
        logPanel_.log(msg, LogPanel::Level::Error);
        return;
    }

    setup.inputDeviceName  = targetIn;
    setup.outputDeviceName = targetOut;
    setup.useDefaultInputChannels  = true;
    setup.useDefaultOutputChannels = true;

    processor_.setConfiguredDeviceNames(targetIn, targetOut);
    const juce::String err = deviceManager_.setAudioDeviceSetup(setup, true);
    if (err.isNotEmpty()) {
        statusBar_.setText("Device error: " + err, juce::dontSendNotification);
        logPanel_.log("Device error: " + err, LogPanel::Level::Error);
    } else {
        refreshInputChannelLayout();
        juce::String resolvedIn, resolvedOut;
        resolveActiveDeviceNames(deviceManager_, resolvedIn, resolvedOut);
        processor_.setConfiguredDeviceNames(resolvedIn, resolvedOut);
        const bool isLoopback = HearGodAudioProcessor::isLoopbackDevice(
            deviceManager_.getCurrentAudioDevice(), resolvedIn, resolvedOut);
        processor_.setLoopbackBlocked(isLoopback);
        if (isLoopback) {
            const juce::String msg = "BLOCKED: Full-duplex loopback device muted";
            statusBar_.setText(msg, juce::dontSendNotification);
            logPanel_.log(msg, LogPanel::Level::Error);
        } else {
            statusBar_.setText("IN: " + resolvedIn + "   OUT: " + resolvedOut,
                               juce::dontSendNotification);
            logPanel_.log("Device -> IN: " + resolvedIn + "  OUT: " + resolvedOut);

            if (!restoringState_
                && setup.outputDeviceName.isNotEmpty()
                && setup.outputDeviceName != lastActiveOutputDevice_)
            {
                lastActiveOutputDevice_ = setup.outputDeviceName;
                handleOutputDeviceChanged(setup.outputDeviceName);
            }
        }
    }
}

void MainComponent::refreshInputChannelLayout()
{
    juce::AudioDeviceManager::AudioDeviceSetup setup;
    deviceManager_.getAudioDeviceSetup(setup);

    const auto layout = readInputChannelLayout(setup.inputDeviceName.toStdString());
    int activeCh = layout.activeChannels;
    if (auto* dev = deviceManager_.getCurrentAudioDevice()) {
        const int bits = dev->getActiveInputChannels().countNumberOfSetBits();
        if (bits > 0)
            activeCh = std::min(bits, MAX_CHANNELS);
    }
    activeInputChannels_ = std::clamp(activeCh, 1, MAX_CHANNELS);

    processor_.setChannelMap(layout.map);
    hrirPanel_.setChannelLayout(layout.map, activeInputChannels_);
    multiMeter_.setChannelLayout(layout.map, stereoEqMode_ ? 2 : activeInputChannels_);
}

void MainComponent::changeListenerCallback(juce::ChangeBroadcaster*)
{
    // Device list changed (plug/unplug) — repopulate combos, preserve selection
    const juce::String prevIn  = inputDeviceCombo_.getText();
    const juce::String prevOut = outputDeviceCombo_.getText();
    populateDeviceCombos();
    selectComboByText(inputDeviceCombo_,  prevIn);
    selectComboByText(outputDeviceCombo_, prevOut);

    juce::String resolvedIn, resolvedOut;
    resolveActiveDeviceNames(deviceManager_, resolvedIn, resolvedOut);
    processor_.setConfiguredDeviceNames(resolvedIn, resolvedOut);

    juce::AudioDeviceManager::AudioDeviceSetup setup;
    deviceManager_.getAudioDeviceSetup(setup);
    if (HearGodAudioProcessor::isLoopbackDevice(
            deviceManager_.getCurrentAudioDevice(), resolvedIn, resolvedOut))
    {
        processor_.setLoopbackBlocked(true);
        setup.inputDeviceName = {};
        setup.useDefaultInputChannels = false;
        setup.inputChannels.clear();
        processor_.setConfiguredDeviceNames("", resolvedOut);
        deviceManager_.setAudioDeviceSetup(setup, true);
        populateDeviceCombos();

        const juce::String msg = "BLOCKED: Loopback device detected after device change";
        statusBar_.setText(msg, juce::dontSendNotification);
        logPanel_.log(msg, LogPanel::Level::Error);
    } else {
        processor_.setLoopbackBlocked(false);
        if (!restoringState_
            && setup.outputDeviceName.isNotEmpty()
            && setup.outputDeviceName != lastActiveOutputDevice_)
        {
            lastActiveOutputDevice_ = setup.outputDeviceName;
            handleOutputDeviceChanged(setup.outputDeviceName);
        }
    }
    refreshInputChannelLayout();
    logPanel_.log("Audio device list updated");
}

juce::String MainComponent::currentOutputDeviceName() const
{
    juce::AudioDeviceManager::AudioDeviceSetup setup;
    deviceManager_.getAudioDeviceSetup(setup);
    if (setup.outputDeviceName.isNotEmpty())
        return setup.outputDeviceName;
    return outputDeviceCombo_.getText();
}

void MainComponent::handleOutputDeviceChanged(const juce::String& deviceName)
{
    if (deviceName.isEmpty())
        return;

    const std::string remembered = deviceProfiles_.eqForDevice(deviceName.toStdString());
    if (!remembered.empty()) {
        const juce::File f(remembered);
        if (f.existsAsFile()) {
            if (lastEqPath_ != f.getFullPathName()) {
                applyEQByPath(f);
                logPanel_.log("Auto-switched EQ for " + deviceName + ": " + f.getFileName());
            }
        } else {
            logPanel_.log("Remembered EQ missing for " + deviceName + ": " + f.getFullPathName(),
                          LogPanel::Level::Warn);
        }
    }

    if (deviceProfiles_.needsJackPrompt(deviceName.toStdString()))
        showJackProfilePrompt();
}

void MainComponent::showJackProfilePrompt()
{
    const auto& jackProfiles = deviceProfiles_.jackHeadphoneProfiles();
    if (jackProfiles.size() < 2)
        return;

    juce::PopupMenu menu;
    menu.addSectionHeader("Which headphone is plugged in?");
    juce::Component::SafePointer<MainComponent> safeThis(this);
    const juce::String currentEq = lastEqPath_;

    for (const auto& jp : jackProfiles) {
        const juce::File f(jp.path);
        const bool isCurrent = (jp.path == currentEq.toStdString());
        menu.addItem(juce::String(jp.name), f.existsAsFile(), isCurrent,
            [safeThis, f] {
                if (!safeThis) return;
                safeThis->applyEQByPath(f);
            });
    }

    auto opts = juce::PopupMenu::Options();
    if (isShowing())
        opts = opts.withTargetComponent(&outputDeviceCombo_);
    menu.showMenuAsync(opts);
}

void MainComponent::performAutoSwitchSystemOutput()
{
    if (!autoSwitchOutput_)
        return;

    const juce::String targetDevice = stereoEqMode_ ? "BlackHole 2ch" : "BlackHole 16ch";
    if (findDeviceName(targetDevice).isEmpty()) {
        logPanel_.log("Auto-switch skipped: " + targetDevice + " not found",
                      LogPanel::Level::Warn);
        return;
    }

    const juce::String curDefault = getDefaultSystemOutputDeviceName();
    if (DeviceProfileStore::shouldSavePreviousOutput(curDefault.toStdString())) {
        savedSystemOutputDevice_ = curDefault;
        deviceProfiles_.setSavedPreviousOutput(curDefault.toStdString());
        if (props_) {
            props_->setValue("savedSystemOutput", savedSystemOutputDevice_);
            props_->saveIfNeeded();
        }
    }

    if (!curDefault.startsWith(targetDevice)) {
        if (setSystemOutputDevice(targetDevice)) {
            logPanel_.log("System output -> " + targetDevice
                          + (savedSystemOutputDevice_.isNotEmpty()
                                 ? (" (saved: " + savedSystemOutputDevice_ + ")")
                                 : juce::String{}));
        } else {
            logPanel_.log("WARNING: failed to switch system output to " + targetDevice,
                          LogPanel::Level::Warn);
        }
    }
}

void MainComponent::restoreSystemOutputOnQuit()
{
    const juce::String curDefault = getDefaultSystemOutputDeviceName();
    if (DeviceProfileStore::shouldRestoreOnQuit(curDefault.toStdString(),
                                                savedSystemOutputDevice_.toStdString()))
    {
        if (setSystemOutputDevice(savedSystemOutputDevice_)) {
            savedSystemOutputDevice_.clear();
            deviceProfiles_.setSavedPreviousOutput({});
            if (props_) {
                props_->removeValue("savedSystemOutput");
                props_->saveIfNeeded();
            }
        }
    }
}

void MainComponent::setAutoSwitchOutputEnabled(bool enabled)
{
    autoSwitchOutput_ = enabled;
    if (props_) {
        props_->setValue("autoSwitchOutput", autoSwitchOutput_);
        props_->saveIfNeeded();
    }

    if (autoSwitchOutput_) {
        performAutoSwitchSystemOutput();
    } else {
        const juce::String curDefault = getDefaultSystemOutputDeviceName();
        if (DeviceProfileStore::shouldRestoreOnQuit(curDefault.toStdString(),
                                                    savedSystemOutputDevice_.toStdString()))
        {
            if (setSystemOutputDevice(savedSystemOutputDevice_)) {
                logPanel_.log("Restored system output -> " + savedSystemOutputDevice_);
                savedSystemOutputDevice_.clear();
                deviceProfiles_.setSavedPreviousOutput({});
                if (props_) {
                    props_->removeValue("savedSystemOutput");
                    props_->saveIfNeeded();
                }
            }
        }
    }
}

} // namespace hearGOD
