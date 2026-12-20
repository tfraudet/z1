// SPDX-License-Identifier: MIT
#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

class Z1Processor;

/// Phase 0 placeholder: dark panel, Z1 logo and ROM status.
/// The skeuomorphic front panel arrives in phase 4.
class Z1Editor final : public juce::AudioProcessorEditor
{
public:
    explicit Z1Editor (Z1Processor&);
    void paint (juce::Graphics&) override;
    void resized() override;

private:
    Z1Processor& processor_;
    juce::TextButton chooseRomButton_ { "ROM folder..." };
    std::unique_ptr<juce::FileChooser> chooser_;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (Z1Editor)
};
