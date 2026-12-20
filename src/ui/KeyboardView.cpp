// SPDX-License-Identifier: MIT
#include "ui/KeyboardView.h"

namespace z1::ui {

namespace {
bool isBlack (int note)
{
    const int n = note % 12;
    return n == 1 || n == 3 || n == 6 || n == 8 || n == 10;
}
} // namespace

void KeyboardView::setLowestNote (int note)
{
    note = juce::jlimit (kLowest, kHighest - kKeys + 1, note);
    if (note == lowest_) return;
    release();
    lowest_ = note;
    repaint();
}

std::vector<KeyboardView::Key> KeyboardView::layout() const
{
    const auto b = getLocalBounds().toFloat();
    int whites = 0;
    for (int i = 0; i < kKeys; ++i) whites += isBlack (lowest_ + i) ? 0 : 1;

    const float w = b.getWidth() / float (whites);
    const float blackW = w * 0.58f, blackH = b.getHeight() * 0.62f;
    // Black keys are not centred on the gap: offset as on a real keyboard.
    static constexpr float offset[12] = { 0, -0.12f, 0, 0.12f, 0, 0, -0.15f, 0, 0, 0, 0.15f, 0 };

    std::vector<Key> keys;
    keys.reserve (kKeys);
    float x = b.getX();
    for (int i = 0; i < kKeys; ++i)
    {
        const int note = lowest_ + i;
        if (isBlack (note))
        {
            const float cx = x + offset[note % 12] * blackW;
            keys.push_back ({ note, { cx - blackW * 0.5f, b.getY(), blackW, blackH }, true });
        }
        else
        {
            keys.push_back ({ note, { x, b.getY(), w, b.getHeight() }, false });
            x += w;
        }
    }
    return keys;
}

int KeyboardView::noteAt (juce::Point<float> p, float* depth) const
{
    const auto keys = layout();
    for (const auto& k : keys)       // black keys first: they are on top
        if (k.black && k.bounds.contains (p))
        {
            if (depth) *depth = (p.y - k.bounds.getY()) / k.bounds.getHeight();
            return k.note;
        }
    for (const auto& k : keys)
        if (! k.black && k.bounds.contains (p))
        {
            if (depth) *depth = (p.y - k.bounds.getY()) / k.bounds.getHeight();
            return k.note;
        }
    return -1;
}

void KeyboardView::paint (juce::Graphics& g)
{
    const auto keys = layout();
    const auto b = getLocalBounds().toFloat();

    // Felt strip behind the keys.
    g.setColour (juce::Colour (0xff120a0a));
    g.fillRect (b);

    for (const auto& k : keys)
    {
        if (k.black) continue;
        auto r = k.bounds.reduced (0.6f, 0.0f).withTrimmedTop (1.0f);
        const bool down = k.note == down_;
        if (down) r = r.withTrimmedTop (2.0f);
        g.setGradientFill (juce::ColourGradient (juce::Colour (down ? 0xffd8d5cc : 0xfff1eee6), r.getX(), r.getY(),
                                                 juce::Colour (down ? 0xffc4c0b6 : 0xffe2ded4), r.getX(), r.getBottom(), false));
        g.fillRoundedRectangle (r, 2.5f);
        // Front lip.
        g.setColour (juce::Colour (down ? 0xffaaa69c : 0xffc9c5ba));
        g.fillRect (r.getX(), r.getBottom() - (down ? 4.0f : 7.0f), r.getWidth(), 1.2f);
        g.setColour (juce::Colour (0x40000000));
        g.drawLine (r.getRight() + 0.3f, r.getY(), r.getRight() + 0.3f, r.getBottom(), 0.8f);
    }

    // Shadow of the panel edge over the keys.
    g.setGradientFill (juce::ColourGradient (juce::Colour (0x70000000), b.getX(), b.getY(),
                                             juce::Colour (0x00000000), b.getX(), b.getY() + 10.0f, false));
    g.fillRect (b.withHeight (10.0f));

    for (const auto& k : keys)
    {
        if (! k.black) continue;
        const bool down = k.note == down_;
        auto r = k.bounds;
        g.setColour (juce::Colour (0x60000000));
        g.fillRoundedRectangle (r.translated (1.5f, 2.0f), 2.0f);
        g.setGradientFill (juce::ColourGradient (juce::Colour (0xff050505), r.getX(), r.getY(),
                                                 juce::Colour (down ? 0xff141414 : 0xff2a2a2c), r.getX(), r.getBottom(), false));
        g.fillRoundedRectangle (r, 2.0f);
        // Top face, shorter when pressed.
        const auto top = r.reduced (r.getWidth() * 0.12f, 0.0f).withTrimmedBottom (r.getHeight() * (down ? 0.05f : 0.1f));
        g.setGradientFill (juce::ColourGradient (juce::Colour (0xff1c1c1e), top.getX(), top.getY(),
                                                 juce::Colour (down ? 0xff26262a : 0xff3a3a3e), top.getX(), top.getBottom(), false));
        g.fillRoundedRectangle (top, 1.5f);
    }
}

void KeyboardView::press (int note, float depth)
{
    if (note == down_) return;
    release();
    if (note < 0) return;
    down_ = note;
    // Front of the key = loud, back = soft (the scanner maps time to velocity in the firmware).
    const int velocity = juce::jlimit (1, 127, juce::roundToInt (20.0f + 107.0f * juce::jlimit (0.0f, 1.0f, depth)));
    if (onNote) onNote (note, velocity);
    repaint();
}

void KeyboardView::release()
{
    if (down_ < 0) return;
    if (onNote) onNote (down_, 0);
    down_ = -1;
    setAftertouch (0.0f);
    repaint();
}

void KeyboardView::setAftertouch (float a)
{
    a = juce::jlimit (0.0f, 1.0f, a);
    if (std::abs (a - aftertouch_) < 0.004f) return;
    aftertouch_ = a;
    if (onAftertouch) onAftertouch (a);
}

void KeyboardView::mouseDown (const juce::MouseEvent& e)
{
    float depth = 0.5f;
    const int note = noteAt (e.position, &depth);
    pressY_ = e.position.y;
    press (note, depth);
}

void KeyboardView::mouseDrag (const juce::MouseEvent& e)
{
    float depth = 0.5f;
    const int note = noteAt (e.position, &depth);
    if (note != down_)
    {
        pressY_ = e.position.y;
        press (note, depth);
        return;
    }
    if (e.isPressureValid()) setAftertouch (e.pressure);
    else setAftertouch ((e.position.y - pressY_) / (float (getHeight()) * 0.35f));
}

void KeyboardView::mouseUp (const juce::MouseEvent&)
{
    release();
}

} // namespace z1::ui
