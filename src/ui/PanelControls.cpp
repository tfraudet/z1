// SPDX-License-Identifier: MIT
#include "ui/PanelControls.h"

namespace za0::ui {

juce::Font legendFont (float height)
{
    return juce::Font (juce::FontOptions (height, juce::Font::bold)).withHorizontalScale (0.92f);
}

// ===========================================================================
// Fader
// ===========================================================================
juce::Rectangle<float> Fader::capBounds() const
{
    const auto b = getLocalBounds().toFloat();
    const float capH = juce::jmin (26.0f, b.getHeight() * 0.2f);
    const float travel = b.getHeight() - capH;
    const float y = b.getY() + (1.0f - value_) * travel;
    return { b.getCentreX() - b.getWidth() * 0.5f, y, b.getWidth(), capH };
}

float Fader::valueAt (float y) const
{
    const auto b = getLocalBounds().toFloat();
    const float capH = capBounds().getHeight();
    return juce::jlimit (0.0f, 1.0f, 1.0f - (y - b.getY() - capH * 0.5f) / (b.getHeight() - capH));
}

void Fader::setValue (float v, bool notify)
{
    v = juce::jlimit (0.0f, 1.0f, v);
    if (juce::exactlyEqual (v, value_)) return;
    value_ = v;
    repaint();
    if (notify && onChange) onChange (value_);
}

void Fader::paint (juce::Graphics& g)
{
    const auto b = getLocalBounds().toFloat();
    const float cx = b.getCentreX();
    const float capH = capBounds().getHeight();

    // Scale marks on both sides.
    g.setColour (colours::legendDim);
    for (int i = 0; i <= 10; ++i)
    {
        const float y = b.getY() + capH * 0.5f + (b.getHeight() - capH) * float (i) / 10.0f;
        const float len = (i % 5 == 0) ? 5.0f : 3.0f;
        g.drawLine (b.getX(), y, b.getX() + len, y, 0.8f);
        g.drawLine (b.getRight() - len, y, b.getRight(), y, 0.8f);
    }

    // Slot.
    const juce::Rectangle<float> slot (cx - 2.5f, b.getY() + 2.0f, 5.0f, b.getHeight() - 4.0f);
    g.setColour (juce::Colours::black);
    g.fillRoundedRectangle (slot, 2.0f);
    g.setColour (juce::Colour (0x30ffffff));
    g.drawLine (slot.getRight() + 0.5f, slot.getY() + 2.0f, slot.getRight() + 0.5f, slot.getBottom() - 2.0f, 0.6f);

    // Cap: dark grey block with grip lines and a white index.
    auto cap = capBounds().reduced (b.getWidth() * 0.18f, 1.0f);
    g.setColour (juce::Colour (0x60000000));
    g.fillRoundedRectangle (cap.translated (0.0f, 2.0f), 2.0f);
    g.setGradientFill (juce::ColourGradient (juce::Colour (0xff4a4b50), cap.getX(), cap.getY(),
                                             juce::Colour (0xff1b1c1f), cap.getX(), cap.getBottom(), false));
    g.fillRoundedRectangle (cap, 2.0f);
    g.setColour (juce::Colour (0x40ffffff));
    for (int i = 1; i < 5; ++i)
    {
        const float y = cap.getY() + cap.getHeight() * float (i) / 5.0f;
        if (i == 2 || i == 3) continue;
        g.drawLine (cap.getX() + 2.0f, y, cap.getRight() - 2.0f, y, 0.6f);
    }
    g.setColour (colours::legend);
    g.fillRect (cap.getX() + 1.5f, cap.getCentreY() - 0.75f, cap.getWidth() - 3.0f, 1.5f);
}

void Fader::mouseDown (const juce::MouseEvent& e)
{
    const auto cap = capBounds();
    dragOffset_ = cap.contains (e.position) ? e.position.y - cap.getCentreY() : 0.0f;
    if (onDragStart) onDragStart();
    setValue (valueAt (e.position.y - dragOffset_), true);
}

void Fader::mouseDrag (const juce::MouseEvent& e)
{
    setValue (valueAt (e.position.y - dragOffset_), true);
}

void Fader::mouseUp (const juce::MouseEvent&)
{
    if (onDragEnd) onDragEnd();
}

void Fader::mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails& w)
{
    if (onDragStart) onDragStart();
    setValue (value_ + w.deltaY * 0.25f, true);
    if (onDragEnd) onDragEnd();
}

// ===========================================================================
// RoundKey
// ===========================================================================
void RoundKey::paint (juce::Graphics& g)
{
    const auto b = getLocalBounds().toFloat();
    const float d = juce::jmin (b.getWidth(), b.getHeight()) - 2.0f * kGlowMargin;
    const auto key = juce::Rectangle<float> (d, d).withCentre (b.getCentre());
    const bool lit = hasLed_ && led_;

    // Glow of a backlit key on the panel around it.
    if (lit)
    {
        g.setGradientFill (juce::ColourGradient (colours::ledOn.withAlpha (0.55f), key.getCentre(),
                                                 colours::ledOn.withAlpha (0.0f), key.getCentre().translated (d * 0.5f + kGlowMargin, 0.0f), true));
        g.fillEllipse (key.expanded (kGlowMargin));
    }

    // Shadow and bezel ring.
    g.setColour (juce::Colour (0x80000000));
    g.fillEllipse (key.translated (0.0f, d * 0.08f));
    g.setColour (juce::Colour (lit ? 0xff3a0806 : 0xff0d0d0f));
    g.fillEllipse (key);

    // Dome: dark plastic, or the translucent cap lit from behind (bright core, deeper red rim).
    const auto dome = key.reduced (d * 0.09f).translated (0.0f, down_ ? d * 0.04f : 0.0f);
    if (lit)
    {
        juce::ColourGradient light (juce::Colour (0xffffc4a8), dome.getCentre().translated (0.0f, d * 0.05f),
                                    juce::Colour (0xffa8140c), dome.getCentre().translated (dome.getWidth() * 0.5f, 0.0f), true);
        light.addColour (0.35, juce::Colour (0xffff6a48));
        light.addColour (0.70, juce::Colour (0xffe8301e));
        g.setGradientFill (light);
    }
    else
    {
        g.setGradientFill (juce::ColourGradient (juce::Colour (down_ ? 0xff2a2b2f : 0xff45464c), dome.getX(), dome.getY(),
                                                 juce::Colour (0xff141518), dome.getRight(), dome.getBottom(), false));
    }
    g.fillEllipse (dome);

    // Specular reflection at the top of the dome.
    const auto spec = juce::Rectangle<float> (dome.getWidth() * 0.5f, dome.getHeight() * 0.22f)
                          .withCentre ({ dome.getCentreX(), dome.getY() + dome.getHeight() * 0.2f });
    g.setGradientFill (juce::ColourGradient (juce::Colours::white.withAlpha (lit ? 0.45f : 0.16f), spec.getCentreX(), spec.getY(),
                                             juce::Colours::white.withAlpha (0.0f), spec.getCentreX(), spec.getBottom(), false));
    g.fillEllipse (spec);
    g.setColour (juce::Colour (lit ? 0x40ffd0c0 : 0x28ffffff));
    g.drawEllipse (dome.reduced (0.5f), 0.7f);
}

void RoundKey::mouseDown (const juce::MouseEvent&)
{
    down_ = true;
    repaint();
    if (onPress) onPress (code_, true);
}

void RoundKey::mouseUp (const juce::MouseEvent&)
{
    down_ = false;
    repaint();
    if (onPress) onPress (code_, false);
}

// ===========================================================================
// FlatKey
// ===========================================================================
void FlatKey::paint (juce::Graphics& g)
{
    auto b = getLocalBounds().toFloat().reduced (0.5f);
    g.setColour (juce::Colour (0x90000000));
    g.fillRoundedRectangle (b.translated (0.0f, 1.5f), 2.0f);
    if (down_) b = b.translated (0.0f, 1.0f);
    g.setGradientFill (juce::ColourGradient (juce::Colour (down_ ? 0xff26272b : 0xff3c3d42), b.getX(), b.getY(),
                                             juce::Colour (0xff17181b), b.getX(), b.getBottom(), false));
    g.fillRoundedRectangle (b, 2.0f);
    g.setColour (juce::Colour (0x30ffffff));
    g.drawLine (b.getX() + 2.0f, b.getY() + 0.8f, b.getRight() - 2.0f, b.getY() + 0.8f, 0.7f);
}

void FlatKey::mouseDown (const juce::MouseEvent&)
{
    down_ = true;
    repaint();
    if (onPress) onPress (code_, true);
}

void FlatKey::mouseUp (const juce::MouseEvent&)
{
    down_ = false;
    repaint();
    if (onPress) onPress (code_, false);
}

// ===========================================================================
// Joystick
// ===========================================================================
juce::Rectangle<float> Joystick::travel() const
{
    const auto b = getLocalBounds().toFloat();
    return b.withSizeKeepingCentre (b.getHeight() * 0.62f, b.getHeight() * 0.62f);
}

void Joystick::paint (juce::Graphics& g)
{
    const auto b = getLocalBounds().toFloat();

    // Raised pill-shaped bezel in glossy black: convex, lit from above, with reflections on the
    // two rounded ends.
    const auto bezel = b.reduced (3.0f, 4.0f);
    const float radius = bezel.getHeight() * 0.47f;
    g.setColour (juce::Colour (0x70000000));                              // contact shadow
    g.fillRoundedRectangle (bezel.translated (0.0f, 3.0f).expanded (1.0f), radius);
    juce::ColourGradient dome (juce::Colour (0xff2c2d31), 0.0f, bezel.getY(), juce::Colour (0xff111214), 0.0f, bezel.getBottom(), false);
    dome.addColour (0.25, juce::Colour (0xff16171a));
    dome.addColour (0.70, juce::Colour (0xff0a0a0c));
    g.setGradientFill (dome);
    g.fillRoundedRectangle (bezel, radius);
    {
        juce::Graphics::ScopedSaveState clip (g);
        juce::Path p;
        p.addRoundedRectangle (bezel, radius);
        g.reduceClipRegion (p);
        const auto glint = [&] (juce::Point<float> c, float rx, float ry, juce::uint8 alpha)
        {
            g.setGradientFill (juce::ColourGradient (juce::Colours::white.withAlpha (alpha), c,
                                                     juce::Colours::white.withAlpha ((juce::uint8) 0), c.translated (rx, 0.0f), true));
            g.fillEllipse (juce::Rectangle<float> (2.0f * rx, 2.0f * ry).withCentre (c));
        };
        glint ({ bezel.getX() + radius * 0.55f, bezel.getCentreY() - radius * 0.15f }, radius * 0.75f, radius * 0.9f, 0x2a);
        glint ({ bezel.getRight() - radius * 0.5f, bezel.getCentreY() - radius * 0.1f }, radius * 0.7f, radius * 0.85f, 0x22);
        glint ({ bezel.getCentreX(), bezel.getY() + 4.0f }, bezel.getWidth() * 0.35f, 6.0f, 0x18);
    }
    g.setColour (juce::Colour (0x2effffff));
    g.drawRoundedRectangle (bezel.reduced (0.5f), radius, 0.8f);

    // Square housing: a frustum whose sloped walls go down to the opening, each wall shaded by
    // its orientation (top in shadow, left lit).
    const auto t = travel();
    const auto frame = t.expanded (t.getWidth() * 0.16f, t.getHeight() * 0.02f);
    const auto hole = t.reduced (t.getWidth() * 0.11f, t.getHeight() * 0.17f);   // deep walls, small opening
    g.setColour (juce::Colour (0x90000000));
    g.fillRoundedRectangle (frame.translated (0.0f, 1.5f).expanded (1.0f), 4.0f);
    g.setColour (juce::Colour (0xff141518));
    g.fillRoundedRectangle (frame, 4.0f);
    const auto wall = [&] (juce::Point<float> a0, juce::Point<float> a1, juce::Point<float> b1, juce::Point<float> b0, juce::Colour c)
    {
        juce::Path w;
        w.startNewSubPath (a0); w.lineTo (a1); w.lineTo (b1); w.lineTo (b0); w.closeSubPath();
        g.setColour (c);
        g.fillPath (w);
        // Darker as the wall goes down into the opening.
        g.setGradientFill (juce::ColourGradient (juce::Colour (0x00000000), (a0 + a1) * 0.5f, juce::Colour (0x90000000), (b0 + b1) * 0.5f, false));
        g.fillPath (w);
    };
    const auto in = frame.reduced (2.0f);
    wall (in.getTopLeft(), in.getTopRight(), hole.getTopRight(), hole.getTopLeft(), juce::Colour (0xff0d0e10));
    wall (in.getTopLeft(), in.getBottomLeft(), hole.getBottomLeft(), hole.getTopLeft(), juce::Colour (0xff2b2c30));
    wall (in.getTopRight(), in.getBottomRight(), hole.getBottomRight(), hole.getTopRight(), juce::Colour (0xff121315));
    wall (in.getBottomLeft(), in.getBottomRight(), hole.getBottomRight(), hole.getBottomLeft(), juce::Colour (0xff1c1d20));
    g.setColour (juce::Colour (0xff020203));
    g.fillRect (hole);
    g.setColour (juce::Colour (0x30ffffff));
    g.drawRoundedRectangle (frame.reduced (0.5f), 4.0f, 0.8f);
    g.setColour (juce::Colour (0x1cffffff));
    g.drawLine (hole.getX(), hole.getBottom(), hole.getRight(), hole.getBottom(), 0.8f);

    // Gimbal seen from above. The up/down axis is a thick horizontal cylinder across the opening,
    // with a window cut in its top that lets the stick swing left/right. Inside it, seen through
    // the window, the left/right axis: a smaller cylinder whose axis runs up/down. Each one's
    // reflection moves as it rolls. The stick rises from the inner cylinder, in the centre.
    const juce::Point<float> c (t.getCentreX() + pos_.x * t.getWidth() * 0.5f, t.getCentreY() + pos_.y * t.getHeight() * 0.5f);
    const float r = t.getWidth() * 0.13f;                               // stick radius
    const juce::Point<float> pivot = t.getCentre();
    // The cylinders turn about their own axes, through the centre: their surface features (the
    // window, the socket) move with the tilt and foreshorten, while their reflections, which depend
    // on the light, stay put. `kArm` = cylinder radius / stick length.
    constexpr float kArm = 0.3f;
    const auto lean = [] (float p) { return std::cos (std::asin (juce::jlimit (-1.0f, 1.0f, p * 0.45f))); };
    const float halfT = t.getHeight() * 0.5f;
    const juce::Point<float> surface (pivot.x, pivot.y + pos_.y * halfT * kArm);      // window centre
    const juce::Point<float> base (pivot.x + pos_.x * halfT * kArm, surface.y);       // where the stick comes out
    {
        juce::Graphics::ScopedSaveState clip (g);
        g.reduceClipRegion (hole.toNearestInt());

        // Shading across a cylinder (0..1 from one edge to the other), reflection at `spot`.
        const auto cylinder = [] (juce::Point<float> e0, juce::Point<float> e1, double spot, float level)
        {
            spot = juce::jlimit (0.12, 0.6, spot);
            const auto lit = [level] (juce::uint32 argb) { return juce::Colour (argb).withMultipliedBrightness (level); };
            juce::ColourGradient grad (juce::Colour (0xff040405), e0, juce::Colour (0xff040405), e1, false);
            grad.addColour (spot - 0.10, lit (0xff222327));
            grad.addColour (spot, lit (0xff74777e));
            grad.addColour (spot + 0.12, lit (0xff2e3034));
            grad.addColour (0.55, lit (0xff1c1d20));
            grad.addColour (0.86, lit (0xff34363a));                    // light bounced from the floor
            grad.addColour (0.95, lit (0xff141517));
            return grad;
        };

        // Outer cylinder (up/down): it fills the opening, the sloped walls of the housing come
        // down onto it and its ends go in under the side walls.
        // The cylinder is much bigger than the opening: only the middle of its curve shows, so
        // its shading never reaches its dark silhouette edges, which are hidden under the walls.
        const auto outer = hole;
        {
            const float cylR = hole.getHeight() * 0.85f;
            const juce::Point<float> e0 (hole.getX(), pivot.y - cylR), e1 (hole.getX(), pivot.y + cylR);
            const auto at = [&] (float y) { return double ((y - e0.y) / (e1.y - e0.y)); };
            const double top = at (hole.getY()), bottom = at (hole.getBottom());
            const double spot = top + (bottom - top) * 0.14;
            juce::ColourGradient grad (juce::Colour (0xff060607), e0, juce::Colour (0xff060607), e1, false);
            grad.addColour (top, juce::Colour (0xff1a1b1e));
            grad.addColour (spot, juce::Colour (0xff6e7178));
            grad.addColour (spot + 0.06, juce::Colour (0xff2c2e32));
            grad.addColour (0.5, juce::Colour (0xff1a1b1e));
            grad.addColour (top + (bottom - top) * 0.88, juce::Colour (0xff303236));   // bounced light
            grad.addColour (bottom, juce::Colour (0xff141517));
            g.setGradientFill (grad);
        }
        g.fillRect (outer);
        // Shadow of the walls where they meet the cylinder (deeper under the top wall).
        const auto edgeShadow = [&] (juce::Point<float> from, juce::Point<float> to, juce::Rectangle<float> area, juce::uint32 argb)
        {
            g.setGradientFill (juce::ColourGradient (juce::Colour (argb), from, juce::Colour (0x00000000), to, false));
            g.fillRect (area);
        };
        const float e = 4.0f;
        edgeShadow (outer.getTopLeft(), outer.getTopLeft().translated (0.0f, e), outer.withHeight (e), 0xb0000000);
        edgeShadow (outer.getBottomLeft(), outer.getBottomLeft().translated (0.0f, -e * 0.6f), outer.withTop (outer.getBottom() - e * 0.6f), 0x80000000);
        edgeShadow (outer.getTopLeft(), outer.getTopLeft().translated (e, 0.0f), outer.withWidth (e), 0x90000000);
        edgeShadow (outer.getTopRight(), outer.getTopRight().translated (-e, 0.0f), outer.withLeft (outer.getRight() - e), 0x90000000);
        // Rim of the opening: the walls end with a thin edge lying over the cylinder.
        g.setColour (juce::Colour (0xff000000));
        g.drawRect (outer, 1.0f);

        // Window in its top, long left/right for the stick's travel.
        const auto window = juce::Rectangle<float> (outer.getWidth() * 0.66f, outer.getHeight() * 0.56f * lean (pos_.y)).withCentre (surface);
        g.setColour (juce::Colour (0xff010101));
        g.fillRoundedRectangle (window, window.getHeight() * 0.3f);
        {
            juce::Graphics::ScopedSaveState inside (g);
            juce::Path w;
            w.addRoundedRectangle (window, window.getHeight() * 0.3f);
            g.reduceClipRegion (w);

            // Inner cylinder (left/right), a vertical band seen through the window, slightly darker
            // since it sits deeper.
            const auto inner = juce::Rectangle<float> (r * 4.2f, window.getHeight()).withCentre (surface);
            g.setGradientFill (cylinder (inner.getTopLeft(), inner.getTopRight(), 0.32, 0.85f));
            g.fillRect (inner);
            // Shadow of the window's upper edge, and the thickness of the outer cylinder's wall.
            g.setGradientFill (juce::ColourGradient (juce::Colour (0xc0000000), 0.0f, window.getY(), juce::Colour (0x00000000), 0.0f, window.getY() + window.getHeight() * 0.35f, false));
            g.fillRect (window);
        }
        g.setColour (juce::Colour (0x30ffffff));                        // lit lower lip of the window
        g.drawLine (window.getX() + 3.0f, window.getBottom() - 0.4f, window.getRight() - 3.0f, window.getBottom() - 0.4f, 0.8f);
        g.setColour (juce::Colour (0xff000000));
        g.drawRoundedRectangle (window, window.getHeight() * 0.3f, 0.8f);

        // Socket in the inner cylinder where the stick goes in.
        const auto socket = juce::Rectangle<float> (r * 2.15f * lean (pos_.x), r * 2.15f * lean (pos_.y)).withCentre (base);
        g.setColour (juce::Colour (0xff050506));
        g.fillEllipse (socket);
        g.setColour (juce::Colour (0x22ffffff));
        g.drawEllipse (socket.reduced (0.5f), 0.7f);
    }

    // Stick: a straight metal rod of constant diameter, seen from above. Its length on screen
    // grows with the tilt; the flat machined top is at the knob position, under the mouse.
    const auto axis = c - base;
    const float len = axis.getDistanceFromOrigin();
    const auto n = len > 0.5f ? juce::Point<float> (-axis.y, axis.x) / len : juce::Point<float> (1.0f, 0.0f);
    {
        juce::Path rod;
        rod.startNewSubPath (base + n * r);
        rod.lineTo (c + n * r);
        rod.lineTo (c - n * r);
        rod.lineTo (base - n * r);
        rod.closeSubPath();
        g.setColour (juce::Colour (0x80000000));                        // shadow on the gimbal
        g.fillPath (rod, juce::AffineTransform::translation (r * 0.35f, r * 0.45f));
        if (len > 0.5f)
        {
            juce::ColourGradient metal (juce::Colour (0xff0c0d0f), base + n * r, juce::Colour (0xff0c0d0f), base - n * r, false);
            metal.addColour (0.28, juce::Colour (0xff74777d));
            metal.addColour (0.45, juce::Colour (0xff35373b));
            metal.addColour (0.80, juce::Colour (0xff1b1c1f));
            g.setGradientFill (metal);
            g.fillPath (rod);
            // The lower part of the rod goes down into the socket, out of the light.
            g.setGradientFill (juce::ColourGradient (juce::Colour (0xd0000000), base, juce::Colour (0x00000000), base + axis * juce::jmin (1.0f, r * 2.5f / len), false));
            g.fillPath (rod);
            // Grip grooves near the top, visible once the rod leans enough.
            if (len > r * 2.5f)
            {
                const auto dir = axis / len;
                g.setColour (juce::Colour (0x90000000));
                for (int i = 1; i <= 3; ++i)
                {
                    const auto p = c - dir * (r * (1.1f + 0.45f * float (i)));
                    g.drawLine ({ p + n * r * 0.95f, p - n * r * 0.95f }, 0.9f);
                }
            }
        }
    }
    // Machined top of the stick: flat disc with a chamfer.
    const auto top = juce::Rectangle<float> (2.0f * r, 2.0f * r).withCentre (c);
    g.setGradientFill (juce::ColourGradient (juce::Colour (0xff2a2b2f), top.getX(), top.getY(), juce::Colour (0xff0e0f11), top.getRight(), top.getBottom(), false));
    g.fillEllipse (top);
    const auto face = top.reduced (r * 0.22f);
    g.setGradientFill (juce::ColourGradient (juce::Colour (0xff9a9da3), face.getCentre().translated (-r * 0.35f, -r * 0.35f),
                                             juce::Colour (0xff3c3e43), face.getCentre().translated (r * 0.8f, r * 0.8f), true));
    g.fillEllipse (face);
    g.setColour (juce::Colour (0x50ffffff));
    g.drawEllipse (top.reduced (0.5f), 0.7f);
}

void Joystick::moveTo (juce::Point<float> p)
{
    p.x = juce::jlimit (-1.0f, 1.0f, p.x);
    p.y = juce::jlimit (-1.0f, 1.0f, p.y);
    if (juce::exactlyEqual (p.x, pos_.x) && juce::exactlyEqual (p.y, pos_.y)) return;
    pos_ = p;
    repaint();
    if (onMove) onMove (pos_.x, -pos_.y);
}

void Joystick::setPosition (float x, float y)
{
    if (active_) return;
    const juce::Point<float> p (juce::jlimit (-1.0f, 1.0f, x), juce::jlimit (-1.0f, 1.0f, -y));
    if (p == pos_) return;
    pos_ = p;
    repaint();
}

void Joystick::mouseDown (const juce::MouseEvent& e)
{
    stopTimer();
    if (! active_)
    {
        active_ = true;
        if (onGestureStart) onGestureStart();
    }
    mouseDrag (e);
}

void Joystick::mouseDrag (const juce::MouseEvent& e)
{
    const auto t = travel();
    moveTo ({ (e.position.x - t.getCentreX()) / (t.getWidth() * 0.5f), (e.position.y - t.getCentreY()) / (t.getHeight() * 0.5f) });
}

void Joystick::mouseUp (const juce::MouseEvent&)
{
    startTimerHz (60);    // spring back to the centre
}

void Joystick::timerCallback()
{
    auto p = pos_ * 0.55f;
    const bool done = std::abs (p.x) < 0.01f && std::abs (p.y) < 0.01f;
    if (done) { p = {}; stopTimer(); }
    moveTo (p);
    if (done && active_)
    {
        active_ = false;
        if (onGestureEnd) onGestureEnd();
    }
}

// ===========================================================================
// CardSlot
// ===========================================================================
void CardSlot::paint (juce::Graphics& g)
{
    const auto b = getLocalBounds().toFloat();
    g.setColour (colours::legend);
    g.setFont (legendFont (7.5f));
    g.drawText ("PROG/SEQ DATA", b.withHeight (10.0f), juce::Justification::centred);

    const juce::Rectangle<float> slot (b.getX() + 2.0f, b.getY() + 14.0f, b.getWidth() - 4.0f, 7.0f);
    g.setColour (juce::Colour (0xff050506));
    g.fillRoundedRectangle (slot, 1.5f);
    g.setColour (juce::Colour (0x40ffffff));
    g.drawLine (slot.getX() + 1.0f, slot.getBottom() + 0.6f, slot.getRight() - 1.0f, slot.getBottom() + 0.6f, 0.6f);

    if (card_.isNotEmpty())
    {
        const auto card = slot.reduced (6.0f, 1.5f);
        g.setColour (juce::Colour (0xff8a8f96));
        g.fillRect (card);
        g.setColour (juce::Colour (0xff1a1b1e));
        g.setFont (juce::FontOptions (5.0f));
        g.drawText (card_, card, juce::Justification::centred, true);
    }
}

} // namespace za0::ui
