// SPDX-License-Identifier: MIT
//
// The ZA0 front panel, laid out in fixed logical coordinates (kWidth x kHeight)
// and scaled as a whole by the editor.
#pragma once

#include "ui/KeyboardView.h"
#include "ui/LcdDisplay.h"
#include "ui/PanelControls.h"

namespace za0::ui {

class PanelView final : public juce::Component
{
public:
    static constexpr int kWidth = 1440, kHeight = 540;

    PanelView();

    // --- outputs to the machine ---
    std::function<void (int code, bool down)> onSwitch;
    std::function<void (int channel, int value)> onAdc;
    std::function<void (int note, int velocity)> onNote;
    std::function<void (float)> onMasterVolume;
    std::function<void()> onMasterGestureStart, onMasterGestureEnd;
    std::function<void (float x, float y)> onJoystick;     // -1..1
    std::function<void()> onJoystickGestureStart, onJoystickGestureEnd;
    std::function<void (float)> onValue;                   // 0..1
    std::function<void()> onValueGestureStart, onValueGestureEnd;
    std::function<void()> onSystem;     // SYSTEM key: ROMs, factory reset, card, size
    std::function<void()> onCardSlot;

    // --- inputs from the machine ---
    LcdDisplay& lcd() noexcept { return lcd_; }
    void setLeds (std::uint16_t leds);
    void setMasterVolume (float v) { masterVolume_.setValue (v); }
    bool isDraggingMaster() const noexcept { return masterDragging_; }
    /// Automation feedback (ignored while the user holds the control).
    void setJoystick (float x, float y) { joystick_.setPosition (x, y); }
    void setValueSlider (float v) { if (! valueDragging_) value_.setValue (v); }
    void setCardName (const juce::String& name) { cardSlot_.setCard (name); }

    void paint (juce::Graphics&) override;
    void resized() override {}

    /// Draws the logo block (the "ZA0" lettering, the MUSIC WORKSTATION strip and the feature
    /// list) in panel coordinates: it spans about x 1264-1414, y 30-158 (also used by the About box).
    static void paintLogo (juce::Graphics&);
    static constexpr float kLogoLeft = 1264.0f, kLogoTop = 30.0f, kLogoRight = 1414.0f, kLogoBottom = 158.0f;
    /// The "ZA0" lettering alone, in panel coordinates (right edge kLogoRight, top kLogoTop,
    /// kLetteringHeight high). Also used for the application icon.
    static juce::Path logoLettering();
    static constexpr float kLetteringHeight = 51.0f;

private:
    /// `area` is in the coordinates of the original layout; `zoom` places it on the panel.
    struct Legend { juce::String text; juce::Rectangle<float> area; juce::Justification just; float size; juce::AffineTransform zoom {}; };

    RoundKey& addRound (int code, int led, juce::Point<float> keyCentre, const juce::String& label, bool labelRight = false);
    FlatKey& addFlat (int code, juce::Rectangle<int> bounds, const juce::String& label);
    void setOctave (int lowest);
    /// Places `c` (bounds in the original layout) through the zoom of its group.
    void place (juce::Component& c, juce::Rectangle<int> bounds, const juce::AffineTransform& zoom);

    LcdDisplay lcd_;
    Fader masterVolume_, value_;
    Joystick joystick_;
    CardSlot cardSlot_;
    KeyboardView keyboard_;
    FlatKey systemKey_ { -1 }, octaveDown_ { -1 }, octaveUp_ { -1 };
    std::vector<std::unique_ptr<RoundKey>> roundKeys_;
    std::vector<std::unique_ptr<FlatKey>> flatKeys_;
    std::vector<std::pair<RoundKey*, int>> ledKeys_;
    std::vector<Legend> legends_;
    juce::AffineTransform zoom_;        // zoom of the group being built (addRound / addFlat)
    juce::Image texture_;
    bool masterDragging_ = false, valueDragging_ = false;
};

} // namespace za0::ui
