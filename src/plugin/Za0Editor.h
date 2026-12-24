// SPDX-License-Identifier: MIT
#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include "plugin/Za0Processor.h"
#include "ui/AboutBox.h"
#include "ui/PanelView.h"

/// Plugin window: the skeuomorphic ZA0 panel, scaled to the window size (fixed ratio).
class Za0Editor final : public juce::AudioProcessorEditor, private juce::Timer
{
public:
    explicit Za0Editor (Za0Processor&);
    ~Za0Editor() override;

    void paint (juce::Graphics&) override {}
    void resized() override;

private:
    void timerCallback() override;
    void showSystemMenu();
    void chooseRomFolder();
    void chooseFactoryData();
    void cardSlotClicked();
    void addCardItems (juce::PopupMenu& menu);
    void insertCard (bool readOnly);
    void showError (const juce::String& title, const juce::String& message);
    void showAbout();
    void setScale (float scale);
    void updateScale();

    Za0Processor& processor_;
    za0::ui::PanelView panel_;
    std::unique_ptr<juce::FileChooser> chooser_;
    std::unique_ptr<za0::ui::AboutBox> about_;
    std::uint32_t displaySequence_ = 0;
    bool busy_ = false;          // factory reset in progress
    bool loadingShown_ = false;  // "loading the factory data" message on the LCD
    bool lastFirmwareLoaded_ = false;
    bool ready_ = false;         // constructed: resized() may record the window scale
    bool scaleChosen_ = false;   // resized by the user: to be saved as the default scale

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (Za0Editor)
};
