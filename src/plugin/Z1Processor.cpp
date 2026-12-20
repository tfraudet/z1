// SPDX-License-Identifier: MIT
#include "plugin/Z1Processor.h"

#include "plugin/Z1Editor.h"

Z1Processor::Z1Processor()
    : AudioProcessor (BusesProperties().withOutput ("Output", juce::AudioChannelSet::stereo(), true))
{
    if (auto env = juce::SystemStats::getEnvironmentVariable ("Z1_ROM_DIR", {}); env.isNotEmpty())
        romDirectory_ = juce::File (env);
    else
        romDirectory_ = defaultRomDirectory();

    loadRoms();
}

juce::File Z1Processor::defaultRomDirectory()
{
    return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
        .getChildFile ("Application Support/Z1/roms");
}

void Z1Processor::setRomDirectory (const juce::File& dir)
{
    romDirectory_ = dir;
    loadRoms();
}

void Z1Processor::loadRoms()
{
    std::string error;
    firmware_ = z1::FirmwareImage::load (romDirectory_.getFullPathName().toStdString(), z1::kFirmwareRev19, error);

    if (firmware_.isValid())
    {
        firmware_.applyBranding();
        romStatus_ = juce::String (z1::kFirmwareRev19.name) + " OK";
    }
    else
    {
        romStatus_ = juce::String (error) + " (" + romDirectory_.getFullPathName() + ")";
    }
}

void Z1Processor::prepareToPlay (double, int) {}

bool Z1Processor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    return layouts.getMainOutputChannelSet() == juce::AudioChannelSet::stereo();
}

void Z1Processor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    juce::ScopedNoDenormals noDenormals;
    // Phase 0: the machine is not emulated yet, output silence.
    buffer.clear();
    midi.clear();
}

juce::AudioProcessorEditor* Z1Processor::createEditor()
{
    return new Z1Editor (*this);
}

void Z1Processor::getStateInformation (juce::MemoryBlock& destData)
{
    juce::ValueTree state ("Z1State");
    state.setProperty ("version", 1, nullptr);
    state.setProperty ("romDirectory", romDirectory_.getFullPathName(), nullptr);

    juce::MemoryOutputStream out (destData, false);
    state.writeToStream (out);
}

void Z1Processor::setStateInformation (const void* data, int sizeInBytes)
{
    auto state = juce::ValueTree::readFromData (data, static_cast<size_t> (sizeInBytes));
    if (! state.isValid() || ! state.hasType ("Z1State"))
        return;

    const juce::String dir = state.getProperty ("romDirectory").toString();
    if (dir.isNotEmpty() && juce::File (dir) != romDirectory_)
        setRomDirectory (juce::File (dir));
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new Z1Processor();
}
