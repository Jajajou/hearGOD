#include "MainComponent.h"
#include <cmath>

namespace hearGOD {

void MainComponent::saveState()
{
    if (!props_) return;
    props_->setValue("sofaPath",         lastSofaPath_);
    {
        juce::StringArray dfeLines;
        for (const auto& [k, v] : dfeBySofa_)
            dfeLines.add(juce::String(k) + "\t" + (v ? "1" : "0"));
        props_->setValue("dfeBySofa", dfeLines.joinIntoString("\n"));
    }
    props_->setValue("eqPath",           lastEqPath_);
    props_->setValue("rawFRPath",        lastRawFRPath_);
    props_->setValue("targetPath",       lastTargetPath_);
    props_->setValue("normFreqIdx",      normFreqCombo_.getSelectedId());
    props_->setValue("rawFROffset",      (double)rawFROffsetSlider_.getValue());
    props_->setValue("inDevice",         inputDeviceCombo_.getText());
    props_->setValue("outDevice",        outputDeviceCombo_.getText());
    props_->setValue("masterGain",       (double)processor_.config().masterGainDb);
    props_->setValue("stereoEq",         stereoEqMode_);
    props_->setValue("autoSwitchOutput", autoSwitchOutput_);
    if (savedSystemOutputDevice_.isNotEmpty())
        props_->setValue("savedSystemOutput", savedSystemOutputDevice_);
    else
        props_->removeValue("savedSystemOutput");
    props_->saveIfNeeded();
    saveDeviceProfiles();
}

void MainComponent::restoreState()
{
    if (!props_) return;

    restoringState_ = true;

    restoreDeviceProfiles();
    autoSwitchOutput_ = props_->getBoolValue("autoSwitchOutput", true);

    // Recover previously saved non-BlackHole system output if a prior run crashed
    const juce::String curDefaultOut = getDefaultSystemOutputDeviceName();
    const juce::String savedFromProps = props_->getValue("savedSystemOutput");
    if (DeviceProfileStore::shouldSavePreviousOutput(curDefaultOut.toStdString())) {
        savedSystemOutputDevice_ = curDefaultOut;
        deviceProfiles_.setSavedPreviousOutput(curDefaultOut.toStdString());
    } else if (DeviceProfileStore::isBlackHoleDevice(curDefaultOut.toStdString())
               && DeviceProfileStore::shouldSavePreviousOutput(savedFromProps.toStdString()))
    {
        savedSystemOutputDevice_ = savedFromProps;
        deviceProfiles_.setSavedPreviousOutput(savedFromProps.toStdString());
    }

    // Restore device selection
    const auto inDev  = props_->getValue("inDevice");
    const auto outDev = props_->getValue("outDevice");
    if (inDev.isNotEmpty()) {
        for (int i = 1; i <= inputDeviceCombo_.getNumItems(); ++i)
            if (inputDeviceCombo_.getItemText(i - 1) == inDev)
                { inputDeviceCombo_.setSelectedId(i, juce::dontSendNotification); break; }
    }
    if (outDev.isNotEmpty()) {
        for (int i = 1; i <= outputDeviceCombo_.getNumItems(); ++i)
            if (outputDeviceCombo_.getItemText(i - 1) == outDev)
                { outputDeviceCombo_.setSelectedId(i, juce::dontSendNotification); break; }
    }
    if (inDev.isNotEmpty() || outDev.isNotEmpty())
        applyDeviceSelection();

    // Restore master gain
    const float gain = (float)props_->getDoubleValue("masterGain", -9.5);
    setMasterGainUi(gain, juce::dontSendNotification);
    processor_.setMasterGainDb(gain);

    // Restore mode
    const bool stereo = props_->getBoolValue("stereoEq", false);
    if (stereo) {
        stereoEqMode_ = true;
        modeBtn_.setToggleState(true, juce::dontSendNotification);
        modeBtn_.setButtonText("Stereo EQ");
        processor_.setStereoEqMode(true);
        multiMeter_.setActiveChannels(2);
        hrirPanel_.setStereoMode(true);
    }

    // Restore per-SOFA DFE toggles before loading SOFA
    dfeBySofa_.clear();
    {
        juce::StringArray dfeLines;
        dfeLines.addLines(props_->getValue("dfeBySofa"));
        for (const auto& line : dfeLines) {
            const int tab = line.lastIndexOfChar('\t');
            if (tab > 0)
                dfeBySofa_[line.substring(0, tab).toStdString()] =
                    (line.substring(tab + 1).trim() == "1");
        }
    }

    // Reload SOFA
    const auto sofaPath = props_->getValue("sofaPath");
    if (sofaPath.isNotEmpty()) {
        const juce::File f(sofaPath);
        if (f.existsAsFile()) {
            lastSofaPath_ = sofaPath;
            loadSOFA(f);
            logPanel_.log("Restored SOFA: " + f.getFileName());
        }
    }

    // Restore norm mode (default 7 = 300-3k Avg) + raw FR offset
    const int normIdx = props_->getIntValue("normFreqIdx", 7);
    if (normIdx >= 1 && normIdx <= 7) {
        normFreqCombo_.setSelectedId(normIdx, juce::dontSendNotification);
        applyNormSelection(normIdx);
    }
    const float rawOffset = (float)props_->getDoubleValue("rawFROffset", 0.0);
    rawFROffsetSlider_.setValue(rawOffset, juce::dontSendNotification);
    eqGraph_.setRawFROffset(rawOffset);

    // Reload Raw FR
    const auto rawFRPath = props_->getValue("rawFRPath");
    if (rawFRPath.isNotEmpty()) {
        const juce::File f(rawFRPath);
        if (f.existsAsFile()) {
            lastRawFRPath_ = rawFRPath;
            loadRawFR(f);
        }
    }

    // Reload Target curve
    const auto targetPath = props_->getValue("targetPath");
    if (targetPath.isNotEmpty()) {
        const juce::File f(targetPath);
        if (f.existsAsFile()) {
            lastTargetPath_ = targetPath;
            loadTargetCurve(f);
        }
    }

    // Reload EQ profiles
    restoreProfiles();

    // If no active EQ was loaded from legacy key, check per-device EQ mapping
    if (lastEqPath_.isEmpty()) {
        const juce::String curOut = currentOutputDeviceName();
        const std::string remembered = deviceProfiles_.eqForDevice(curOut.toStdString());
        if (!remembered.empty()) {
            const juce::File f(remembered);
            if (f.existsAsFile())
                applyEQByPath(f);
        }
    }

    lastActiveOutputDevice_ = currentOutputDeviceName();
    restoringState_ = false;

    // Auto-switch system output to BlackHole on launch (preserving previous output)
    performAutoSwitchSystemOutput();
}

} // namespace hearGOD
