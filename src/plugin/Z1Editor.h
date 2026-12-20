// SPDX-License-Identifier: MIT
#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_audio_utils/juce_audio_utils.h>

#include "plugin/Z1Processor.h"

/// LCD 40x2 drawn from the emulated HD44780 content.
class Z1LcdComponent final : public juce::Component
{
public:
    void setState (const Z1DisplayState& s) { state_ = s; repaint(); }
    void paint (juce::Graphics&) override;

private:
    Z1DisplayState state_;
};

/// Momentary panel switch with an optional LED.
class Z1PanelButton final : public juce::Button
{
public:
    Z1PanelButton (const juce::String& label, int code, int led) : juce::Button (label), code_ (code), led_ (led) {}

    std::function<void (int code, bool down)> onPress;
    void setLed (bool on) { if (on != ledOn_) { ledOn_ = on; repaint(); } }
    int led() const noexcept { return led_; }

    void paintButton (juce::Graphics&, bool highlighted, bool down) override;
    void mouseDown (const juce::MouseEvent& e) override { juce::Button::mouseDown (e); if (onPress) onPress (code_, true); }
    void mouseUp (const juce::MouseEvent& e) override { juce::Button::mouseUp (e); if (onPress) onPress (code_, false); }

private:
    int code_, led_;
    bool ledOn_ = false;
};

/// Provisional front panel (phase 3): working LCD, switches, LEDs and keyboard.
/// The skeuomorphic panel arrives in phase 4.
class Z1Editor final : public juce::AudioProcessorEditor,
                       private juce::Timer,
                       private juce::MidiKeyboardState::Listener
{
public:
    explicit Z1Editor (Z1Processor&);
    ~Z1Editor() override;

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    void timerCallback() override;
    void handleNoteOn (juce::MidiKeyboardState*, int, int note, float velocity) override;
    void handleNoteOff (juce::MidiKeyboardState*, int, int note, float) override;

    Z1Processor& processor_;
    Z1LcdComponent lcd_;
    std::vector<std::unique_ptr<Z1PanelButton>> buttons_;
    juce::MidiKeyboardState keyboardState_;
    juce::MidiKeyboardComponent keyboard_ { keyboardState_, juce::MidiKeyboardComponent::horizontalKeyboard };
    juce::TextButton chooseRomButton_ { "ROM folder..." };
    juce::TextButton factoryResetButton_ { "Factory reset..." };
    std::unique_ptr<juce::FileChooser> chooser_;
    std::uint32_t displaySequence_ = 0;
    juce::String status_;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (Z1Editor)
};
