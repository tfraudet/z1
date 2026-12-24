// SPDX-License-Identifier: MIT
#include "ui/KeyboardView.h"

namespace za0::ui {

namespace {
constexpr float kFrontRadius = 5.0f;   // front corners of the white keys
constexpr float kPressDrop = 2.0f;     // a pressed white key looks this much shorter at the front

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
    const float bedH = b.getHeight() - overhang_;
    const float whiteH = overhang_ > 0.0f ? b.getHeight() - kShadowRoom : b.getHeight();
    const float blackW = w * 0.58f, blackH = bedH * 0.62f;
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
            keys.push_back ({ note, { x, b.getY(), w, whiteH }, false });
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

    // Felt strip behind the keys (the key bed only: below it, the case shows between the keys).
    const auto bed = b.withTrimmedBottom (overhang_);
    g.setColour (juce::Colour (0xff120a0a));
    g.fillRect (bed);

    // Shadows of the overhanging white keys on the front edge of the case.
    if (overhang_ > 0.0f)
    {
        juce::Graphics::ScopedSaveState clip (g);
        g.reduceClipRegion (b.withTop (bed.getBottom()).toNearestInt());
        for (const auto& k : keys)
        {
            if (k.black) continue;
            // A pressed key is closer to the case: shorter, tighter shadow.
            const bool down = k.note == down_;
            const auto r = k.bounds.reduced (0.6f, 0.0f).withTrimmedBottom (down ? kPressDrop : 0.0f);
            g.setColour (juce::Colour (0x50000000));
            g.fillRoundedRectangle (r.translated (0.8f, down ? 1.5f : 3.0f).expanded (0.6f, 0.0f), kFrontRadius + 0.5f);
            g.setColour (juce::Colour (0x70000000));
            g.fillRoundedRectangle (r.translated (0.4f, down ? 0.8f : 1.5f), kFrontRadius);
        }
    }

    for (const auto& k : keys)
    {
        if (k.black) continue;
        const bool down = k.note == down_;
        // A pressed key is a rigid plank tilting about its back: seen from above it only gets
        // shorter at the front and, being a flat surface, uniformly a little darker. No gradient
        // or wedge of shade along it, which would read as the key bending.
        const auto r = k.bounds.reduced (0.6f, 0.0f).withTrimmedTop (1.0f).withTrimmedBottom (down ? kPressDrop : 0.0f);
        juce::Path key;
        // Square at the back (under the panel), well rounded at the front.
        key.addRoundedRectangle (r.getX(), r.getY(), r.getWidth(), r.getHeight(), kFrontRadius, kFrontRadius, false, false, true, true);
        g.setGradientFill (juce::ColourGradient (juce::Colour (down ? 0xffdcd8cf : 0xfff1eee6), r.getX(), r.getY(),
                                                 juce::Colour (down ? 0xffcdc9bf : 0xffe2ded4), r.getX(), r.getBottom(), false));
        g.fillPath (key);
        if (down)
        {
            // The neighbouring keys stand higher: a thin even shade along both sides.
            juce::Graphics::ScopedSaveState clip (g);
            g.reduceClipRegion (key);
            const float sw = 2.5f;
            for (const bool left : { true, false })
            {
                const float edge = left ? r.getX() : r.getRight(), dir = left ? 1.0f : -1.0f;
                g.setGradientFill (juce::ColourGradient (juce::Colour (0x30000000), edge, 0.0f, juce::Colour (0x00000000), edge + dir * sw, 0.0f, false));
                g.fillRect (juce::Rectangle<float> (left ? r.getX() : r.getRight() - sw, r.getY(), sw, r.getHeight()));
            }
        }
        g.setColour (juce::Colour (0x40000000));
        g.drawLine (r.getRight() + 0.3f, r.getY(), r.getRight() + 0.3f, r.getBottom() - kFrontRadius, 0.8f);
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

} // namespace za0::ui
