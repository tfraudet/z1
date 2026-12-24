// SPDX-License-Identifier: MIT
#include "ui/LcdDisplay.h"

#include "ui/LcdFont.h"

namespace za0::ui {

namespace {
constexpr int kColumns = 40;
constexpr int kRows = 2;
constexpr int kDotsX = 6;      // 5 dots + 1 gap
constexpr int kDotsY = 8;      // 7 dots + cursor line
} // namespace

LcdDisplay::LcdDisplay()
{
    setOpaque (true);
    startTimer (400);          // HD44780 blink period is ~0.4 s per phase at 270 kHz
}

void LcdDisplay::setState (const Za0DisplayState& s)
{
    state_ = s;
    showMessage_ = false;
    repaint();
}

void LcdDisplay::setMessage (const juce::String& line1, const juce::String& line2)
{
    Za0DisplayState s;
    s.chars.fill (0x20);
    const juce::String lines[2] = { line1, line2 };
    for (int r = 0; r < kRows; ++r)
        for (int c = 0; c < juce::jmin (kColumns, lines[r].length()); ++c)
            s.chars[size_t (r * kColumns + c)] = std::uint8_t (juce::jlimit (0x20, 0x7F, int (lines[r][c])));
    s.displayOn = true;
    state_ = s;
    showMessage_ = true;
    repaint();
}

void LcdDisplay::timerCallback()
{
    blinkPhase_ = ! blinkPhase_;
    if (state_.displayOn && state_.blinkOn && state_.cursorRow >= 0) repaint();
}

void LcdDisplay::glyph (std::uint8_t code, std::uint8_t rows[8]) const
{
    std::fill (rows, rows + 8, std::uint8_t (0));
    if (code < 0x10)                       // CGRAM, 08-0F mirror 00-07
    {
        for (int i = 0; i < 8; ++i) rows[i] = state_.cgram[size_t ((code & 7) * 8 + i)] & 0x1F;
    }
    else if (code >= 0x20 && code < 0x80)
    {
        for (int i = 0; i < 7; ++i) rows[i] = kLcdFont[code - 0x20][i];
    }
    else if (code == 0xFF)                 // full block
    {
        std::fill (rows, rows + 8, std::uint8_t (0x1F));
    }
}

void LcdDisplay::paint (juce::Graphics& g)
{
    const auto b = getLocalBounds().toFloat();

    // Backlight: yellow-green, slightly brighter in the middle.
    const bool on = state_.displayOn;
    g.setGradientFill (juce::ColourGradient (juce::Colour (0xffb9cf3c), b.getCentreX(), b.getCentreY(),
                                             juce::Colour (0xff93ab22), b.getX(), b.getY(), true));
    g.fillRect (b);

    // Text area: 40 x 2 cells, centred with a margin.
    const float margin = b.getHeight() * 0.14f;
    const auto text = b.reduced (margin * 1.3f, margin);
    const float pitchX = text.getWidth() / float (kColumns * kDotsX - 1);
    const float rowGap = 2.2f * pitchX;
    const float pitchY = juce::jmin (pitchX * 1.12f, (text.getHeight() - rowGap) / float (kRows * kDotsY));
    const float dotW = pitchX * 0.86f, dotH = pitchY * 0.88f;
    const float y0 = text.getCentreY() - (float (kRows * kDotsY) * pitchY + rowGap) * 0.5f;

    juce::RectangleList<float> lit, unlit;
    lit.ensureStorageAllocated (2000);
    unlit.ensureStorageAllocated (6400);

    for (int r = 0; r < kRows; ++r)
    {
        const float cy = y0 + float (r) * (float (kDotsY) * pitchY + rowGap);
        for (int c = 0; c < kColumns; ++c)
        {
            std::uint8_t rows[8];
            glyph (state_.chars[size_t (r * kColumns + c)], rows);

            const bool cursorHere = on && r == state_.cursorRow && c == state_.cursorColumn;
            if (cursorHere && state_.cursorOn) rows[7] = 0x1F;
            if (cursorHere && state_.blinkOn && blinkPhase_) std::fill (rows, rows + 8, std::uint8_t (0x1F));

            const float cx = text.getX() + float (c * kDotsX) * pitchX;
            for (int y = 0; y < 8; ++y)
                for (int x = 0; x < 5; ++x)
                {
                    const juce::Rectangle<float> dot (cx + float (x) * pitchX, cy + float (y) * pitchY, dotW, dotH);
                    if (on && (rows[y] & (0x10 >> x))) lit.addWithoutMerging (dot);
                    else unlit.addWithoutMerging (dot);
                }
        }
    }

    g.setColour (juce::Colour (0x12203000));
    g.fillRectList (unlit);
    g.setColour (juce::Colour (0xe0202a0c));
    g.fillRectList (lit);

    // Smoked window: darker towards the edges, a faint reflection on top.
    g.setGradientFill (juce::ColourGradient (juce::Colour (0x00000000), b.getCentreX(), b.getCentreY(),
                                             juce::Colour (0x50000000), b.getX(), b.getCentreY(), true));
    g.fillRect (b);
    g.setGradientFill (juce::ColourGradient (juce::Colour (0x1cffffff), b.getX(), b.getY(),
                                             juce::Colour (0x00ffffff), b.getX(), b.getY() + b.getHeight() * 0.45f, false));
    g.fillRect (b);
}

} // namespace za0::ui
