// SPDX-License-Identifier: MIT
#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include "rom/RomSet.h"

class Z1Processor final : public juce::AudioProcessor
{
public:
    Z1Processor();
    ~Z1Processor() override = default;

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using AudioProcessor::processBlock;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return "Z1"; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return true; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 0.0; }

    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return "Z1"; }
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock& destData) override;
    void setStateInformation (const void* data, int sizeInBytes) override;

    /// Folder holding the user-supplied ROM dumps.
    static juce::File defaultRomDirectory();
    juce::File getRomDirectory() const { return romDirectory_; }
    void setRomDirectory (const juce::File& dir);

    bool isFirmwareLoaded() const noexcept { return firmware_.isValid(); }
    juce::String getRomStatus() const { return romStatus_; }

private:
    void loadRoms();

    juce::File romDirectory_;
    z1::FirmwareImage firmware_;
    juce::String romStatus_;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (Z1Processor)
};
