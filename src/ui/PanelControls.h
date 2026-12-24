// SPDX-License-Identifier: MIT
//
// Vector-drawn front panel controls. Everything is painted with paths and
// gradients so that the panel stays sharp at any scale.
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

namespace za0::ui {

namespace colours {
const juce::Colour chassisTop    { 0xff2d2e32 };
const juce::Colour chassisBottom { 0xff1f2023 };
const juce::Colour legend        { 0xffd9d9d6 };   // white silk-screen
const juce::Colour legendDim     { 0xff9a9a98 };
const juce::Colour ledOn         { 0xffff2a1a };
const juce::Colour ledOff        { 0xff4a1410 };
const juce::Colour bezel         { 0xff0c0c0d };
} // namespace colours

/// Silk-screened label font (condensed, uppercase).
juce::Font legendFont (float height);

/// Vertical fader (MASTER VOLUME, VALUE). Value 0-1, bottom = 0.
class Fader final : public juce::Component
{
public:
    std::function<void (float)> onChange;
    std::function<void()> onDragStart, onDragEnd;

    void setValue (float v, bool notify = false);
    float getValue() const noexcept { return value_; }

    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;

private:
    juce::Rectangle<float> capBounds() const;
    float valueAt (float y) const;

    float value_ = 0.0f;
    float dragOffset_ = 0.0f;
};

/// Small round momentary key. Keys with an LED are backlit: the translucent cap glows red
/// when the LED is on (no separate LED, as on the hardware).
class RoundKey final : public juce::Component
{
public:
    RoundKey (int code, bool hasLed) : code_ (code), hasLed_ (hasLed) {}
    static constexpr float kGlowMargin = 4.0f;   // space around the cap for its glow

    std::function<void (int code, bool down)> onPress;
    void setLed (bool on) { if (on != led_) { led_ = on; repaint(); } }
    bool hasLed() const noexcept { return hasLed_; }
    bool isLedOn() const noexcept { return led_; }

    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;

private:
    int code_;
    bool hasLed_;
    bool led_ = false, down_ = false;
};

/// Flat rectangular key (UP/DOWN, PAGE, CURSOR A-H).
class FlatKey final : public juce::Component
{
public:
    explicit FlatKey (int code) : code_ (code) {}

    std::function<void (int code, bool down)> onPress;

    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;

private:
    int code_;
    bool down_ = false;
};

/// Self-centring joystick. x: -1 (left) .. +1 (right), y: -1 (down) .. +1 (up).
class Joystick final : public juce::Component, private juce::Timer
{
public:
    std::function<void (float x, float y)> onMove;
    /// From the press to the end of the spring-back.
    std::function<void()> onGestureStart, onGestureEnd;

    /// Shows a position set elsewhere (automation); ignored while the stick is held or returning.
    void setPosition (float x, float y);
    bool isActive() const noexcept { return active_; }

    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;

private:
    void timerCallback() override;
    void moveTo (juce::Point<float> p);
    juce::Rectangle<float> travel() const;

    juce::Point<float> pos_;     // -1..1, y down
    bool active_ = false;
};

/// PROG/SEQ DATA card slot. Click to insert or eject a card image.
class CardSlot final : public juce::Component
{
public:
    std::function<void()> onClick;
    void setCard (const juce::String& name) { card_ = name; repaint(); }

    void paint (juce::Graphics&) override;
    void mouseUp (const juce::MouseEvent& e) override { if (contains (e.getPosition()) && onClick) onClick(); }

private:
    juce::String card_;
};

} // namespace za0::ui
