// SPDX-License-Identifier: MIT
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include "ui/DisplayState.h"

namespace za0::ui {

/// 40x2 backlit dot-matrix LCD drawn from the emulated HD44780 content.
/// Glyphs come from an original 5x7 font (LcdFont.h); codes 00-0F use the CGRAM.
class LcdDisplay final : public juce::Component, private juce::Timer
{
public:
    LcdDisplay();

    void setState (const Za0DisplayState& s);
    /// Text shown instead of the emulated display (e.g. ROMs missing). Empty = none.
    void setMessage (const juce::String& line1, const juce::String& line2);

    void paint (juce::Graphics&) override;

private:
    void timerCallback() override;
    /// 8 rows of 5 bits for a character code.
    void glyph (std::uint8_t code, std::uint8_t rows[8]) const;

    Za0DisplayState state_;
    bool showMessage_ = false;
    bool blinkPhase_ = false;
};

} // namespace za0::ui
