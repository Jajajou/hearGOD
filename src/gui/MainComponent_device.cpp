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

    // Ear safety: never leave setup configured with input == output (loopback).
    deviceManager_.getAudioDeviceSetup(setup);
    auto* dev = deviceManager_.getCurrentAudioDevice();
    if (isSameAudioDeviceName(setup.inputDeviceName.toStdString(),
                              setup.outputDeviceName.toStdString())
        || HearGodAudioProcessor::isLoopbackDevice(dev))
    {
        processor_.setLoopbackBlocked(true);

        // Try to keep output device and switch input off, or pick a distinct output device.
        if (auto* type = deviceManager_.getCurrentDeviceTypeObject()) {
            const auto outNames = type->getDeviceNames(false);
            juce::String altOut;
            for (const auto& candidate : outNames) {
                if (!isSameAudioDeviceName(setup.inputDeviceName.toStdString(),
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
            deviceManager_.setAudioDeviceSetup(setup, true);
        }

        deviceManager_.getAudioDeviceSetup(setup);
        const bool stillSame = isSameAudioDeviceName(setup.inputDeviceName.toStdString(),
                                                     setup.outputDeviceName.toStdString())
                            || HearGodAudioProcessor::isLoopbackDevice(deviceManager_.getCurrentAudioDevice());
        processor_.setLoopbackBlocked(stillSame);
        logPanel_.log("BLOCKED loopback device configuration at startup", LogPanel::Level::Error);
        statusBar_.setText("BLOCKED: Input and output cannot be the same device",
                           juce::dontSendNotification);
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

    const juce::String err = deviceManager_.setAudioDeviceSetup(setup, true);
    if (err.isNotEmpty()) {
        statusBar_.setText("Device error: " + err, juce::dontSendNotification);
        logPanel_.log("Device error: " + err, LogPanel::Level::Error);
    } else {
        refreshInputChannelLayout();
        const bool isLoopback = HearGodAudioProcessor::isLoopbackDevice(deviceManager_.getCurrentAudioDevice());
        processor_.setLoopbackBlocked(isLoopback);
        if (isLoopback) {
            const juce::String msg = "BLOCKED: Full-duplex loopback device muted";
            statusBar_.setText(msg, juce::dontSendNotification);
            logPanel_.log(msg, LogPanel::Level::Error);
        } else {
            statusBar_.setText("IN: " + setup.inputDeviceName + "   OUT: " + setup.outputDeviceName,
                               juce::dontSendNotification);
            logPanel_.log("Device -> IN: " + setup.inputDeviceName + "  OUT: " + setup.outputDeviceName);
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

    juce::AudioDeviceManager::AudioDeviceSetup setup;
    deviceManager_.getAudioDeviceSetup(setup);
    if (isSameAudioDeviceName(setup.inputDeviceName.toStdString(),
                              setup.outputDeviceName.toStdString())
        || HearGodAudioProcessor::isLoopbackDevice(deviceManager_.getCurrentAudioDevice()))
    {
        processor_.setLoopbackBlocked(true);
        setup.inputDeviceName = {};
        setup.useDefaultInputChannels = false;
        setup.inputChannels.clear();
        deviceManager_.setAudioDeviceSetup(setup, true);
        populateDeviceCombos();

        const juce::String msg = "BLOCKED: Loopback device detected after device change";
        statusBar_.setText(msg, juce::dontSendNotification);
        logPanel_.log(msg, LogPanel::Level::Error);
    } else {
        processor_.setLoopbackBlocked(false);
    }
    refreshInputChannelLayout();
    logPanel_.log("Audio device list updated");
}

} // namespace hearGOD
