// SPDX-License-Identifier: MIT
#include "ui/PanelView.h"

#include "machine/M1Machine.h"
#include "machine/Panel.h"

namespace za0::ui {

namespace {
using machine::switchCode;
namespace m = machine;

constexpr float kKeyD = 17.0f;                         // round key diameter (before zoom)

// Upper panel: each group of controls is laid out in its original coordinates and enlarged by
// kUiZoom about its top left corner `o`, which lands at `n` on the panel.
constexpr float kUiZoom = 1.2f;
juce::AffineTransform zoom (float ox, float oy, float nx, float ny)
{
    return juce::AffineTransform::translation (-ox, -oy).scaled (kUiZoom).translated (nx, ny);
}
const auto kZoomSystem = zoom (40, 34, 78.0f - 29.0f * kUiZoom, 26);   // centred above MASTER VOLUME
const auto kZoomMaster = zoom (135, 104, 30, 80);
const auto kZoomModes  = zoom (330, 124, 160, 96);
const auto kZoomLcd    = zoom (440, 124, 310, 96);
const auto kZoomRight  = zoom (1095, 124, 1100, 96);                    // numeric pad and sequencer keys
const auto kZoomCard   = zoom (1096, 52, 1100, 32);
const juce::Rectangle<float> kLcdWindow { 440, 124, 640, 140 };
// Lower section: end cheeks, joystick platform, keyboard, and the rounded front lip.
constexpr float kLowerTop = 310.0f;                    // bottom edge of the upper panel
constexpr float kCheekW = 34.0f;                       // width of each end cheek
constexpr float kLipTop = 518.0f, kLipBottom = 538.0f; // rounded front edge of the case
const juce::Rectangle<float> kPlatform { 37, kLowerTop, 236, kLipBottom - kLowerTop }; // flat face, rolls under at the bottom
const juce::Rectangle<int> kKeyboard { 278, 318, 1122, 218 };   // bed down to y = 515, white keys over the lip
constexpr float kKeyBedBottom = 515.0f;

juce::Image makeTexture()
{
    // Fine grain of the black painted metal (deterministic noise, tiled).
    juce::Image img (juce::Image::ARGB, 96, 96, true);
    juce::Random rng (0x5a31);
    for (int y = 0; y < img.getHeight(); ++y)
        for (int x = 0; x < img.getWidth(); ++x)
        {
            const auto v = std::uint8_t (rng.nextInt (256));
            img.setPixelAt (x, y, juce::Colour (v, v, v, std::uint8_t (rng.nextInt (14))));
        }
    return img;
}
} // namespace

PanelView::PanelView()
{
    setSize (kWidth, kHeight);
    texture_ = makeTexture();
    setOpaque (true);

    // ---- MASTER VOLUME and SYSTEM ----
    addAndMakeVisible (masterVolume_);
    place (masterVolume_, { 160, 132, 30, 112 }, kZoomMaster);
    masterVolume_.onChange = [this] (float v) { if (onMasterVolume) onMasterVolume (v); };
    masterVolume_.onDragStart = [this] { masterDragging_ = true; if (onMasterGestureStart) onMasterGestureStart(); };
    masterVolume_.onDragEnd = [this] { masterDragging_ = false; if (onMasterGestureEnd) onMasterGestureEnd(); };
    legends_.push_back ({ "MASTER\nVOLUME", { 135, 104, 80, 22 }, juce::Justification::centredBottom, 8.0f, kZoomMaster });

    addAndMakeVisible (systemKey_);
    place (systemKey_, { 52, 48, 34, 12 }, kZoomSystem);
    systemKey_.onPress = [this] (int, bool down) { if (! down && onSystem) onSystem(); };
    legends_.push_back ({ "SYSTEM", { 40, 34, 58, 10 }, juce::Justification::centred, 7.0f, kZoomSystem });

    // ---- mode keys: two columns, LED on the left of each key ----
    const struct { const char* name; const char* label; int led; int col, row; } modes[] = {
        { "int", "INT", m::LedInt, 0, 0 },        { "card", "CARD", -1, 1, 0 },
        { "combi", "COMBI", m::LedCombi, 0, 1 },  { "edit-combi", "EDIT COMBI", m::LedEditCombi, 1, 1 },
        { "prog", "PROG", m::LedProg, 0, 2 },     { "edit-prog", "EDIT PROG", m::LedEditProg, 1, 2 },
        { "seq", "SEQ", m::LedSeq, 0, 3 },        { "global", "GLOBAL", m::LedGlobal, 1, 3 },
    };
    zoom_ = kZoomModes;
    for (const auto& k : modes)
        addRound (switchCode (k.name), k.led, { 356.0f + 52.0f * float (k.col), 150.0f + 33.0f * float (k.row) }, k.label);

    // ---- LCD window ----
    zoom_ = kZoomLcd;
    addAndMakeVisible (value_);
    place (value_, { 452, 146, 26, 108 }, zoom_);
    value_.setValue (0.0f);
    value_.onChange = [this] (float v) { if (onValue) onValue (v); };
    value_.onDragStart = [this] { valueDragging_ = true; if (onValueGestureStart) onValueGestureStart(); };
    value_.onDragEnd = [this] { valueDragging_ = false; if (onValueGestureEnd) onValueGestureEnd(); };
    legends_.push_back ({ "VALUE", { 445, 130, 40, 10 }, juce::Justification::centred, 7.0f, zoom_ });

    addFlat (switchCode ("up"), { 488, 152, 36, 18 }, "UP");
    addFlat (switchCode ("down"), { 488, 196, 36, 18 }, "DOWN");

    addAndMakeVisible (lcd_);
    place (lcd_, { 546, 138, 466, 66 }, zoom_);

    const char* cursor[] = { "a", "b", "c", "d", "e", "f", "g", "h" };
    for (int i = 0; i < 8; ++i)
    {
        const int w = 466 / 8;
        addFlat (switchCode (cursor[i]), { 546 + i * w + 3, 228, w - 6, 12 }, juce::String::charToString (juce::juce_wchar ('A' + i)));
    }
    legends_.push_back ({ "CURSOR POSITION", { 546, 244, 466, 10 }, juce::Justification::centred, 7.0f, zoom_ });

    addFlat (switchCode ("page+"), { 1026, 152, 42, 18 }, "PAGE +");
    addFlat (switchCode ("page-"), { 1026, 196, 42, 18 }, "PAGE " + juce::String::charToString (juce::juce_wchar (0x2212)));

    // ---- numeric pad, BANK HOLD, COMPARE ----
    zoom_ = kZoomRight;
    const char* pad[4][3] = { { "7", "8", "9" }, { "4", "5", "6" }, { "1", "2", "3" }, { "bank-hold", "0", "compare" } };
    const char* padLabel[4][3] = { { "7", "8", "9" }, { "4", "5", "6" }, { "1", "2", "3" }, { "BANK HOLD", "0", "COMPARE" } };
    for (int r = 0; r < 4; ++r)
        for (int c = 0; c < 3; ++c)
        {
            const bool bankHold = r == 3 && c == 0;
            const bool compare = r == 3 && c == 2;
            addRound (switchCode (pad[r][c]), bankHold ? m::LedBankHold : (compare ? m::LedCompare : -1),
                      { 1118.0f + 36.0f * float (c), 146.0f + 33.0f * float (r) }, padLabel[r][c]);
        }

    // ---- sequencer keys ----
    addRound (switchCode ("rec"), m::LedRec, { 1222.0f, 212.0f }, "REC", true);
    addRound (switchCode ("start-stop"), -1, { 1222.0f, 245.0f }, "START/STOP", true);

    // ---- card slot ----
    addAndMakeVisible (cardSlot_);
    place (cardSlot_, { 1096, 52, 104, 26 }, kZoomCard);
    cardSlot_.onClick = [this] { if (onCardSlot) onCardSlot(); };

    // ---- joystick and octave keys on the left platform (not zoomed) ----
    zoom_ = {};
    addAndMakeVisible (joystick_);
    joystick_.setBounds (65, 334, 180, 120);
    joystick_.onMove = [this] (float x, float y) { if (onJoystick) onJoystick (x, y); };
    joystick_.onGestureStart = [this] { if (onJoystickGestureStart) onJoystickGestureStart(); };
    joystick_.onGestureEnd = [this] { if (onJoystickGestureEnd) onJoystickGestureEnd(); };

    addAndMakeVisible (octaveDown_);
    addAndMakeVisible (octaveUp_);
    octaveDown_.setBounds (92, 486, 34, 13);
    octaveUp_.setBounds (184, 486, 34, 13);
    octaveDown_.onPress = [this] (int, bool down) { if (down) setOctave (keyboard_.getLowestNote() - 12); };
    octaveUp_.onPress = [this] (int, bool down) { if (down) setOctave (keyboard_.getLowestNote() + 12); };
    legends_.push_back ({ "OCTAVE", { 105, 466, 100, 10 }, juce::Justification::centred, 7.0f });

    // ---- keyboard ----
    addAndMakeVisible (keyboard_);
    keyboard_.setBounds (kKeyboard);
    keyboard_.setFrontOverhang (float (kKeyboard.getBottom()) - kKeyBedBottom);
    keyboard_.onNote = [this] (int note, int velocity) { if (onNote) onNote (note, velocity); };
    keyboard_.onAftertouch = [this] (float a) { if (onAdc) onAdc (m::M1Machine::AdcAftertouch, juce::roundToInt (a * 255.0f)); };
}

RoundKey& PanelView::addRound (int code, int led, juce::Point<float> c, const juce::String& label, bool labelRight)
{
    auto key = std::make_unique<RoundKey> (code, led >= 0);
    // Centred on the key, with a margin for the glow of backlit keys.
    const float size = kKeyD + RoundKey::kGlowMargin * 2.0f;
    place (*key, juce::Rectangle<float> (size, size).withCentre (c).getSmallestIntegerContainer(), zoom_);
    key->onPress = [this] (int k, bool down) { if (onSwitch) onSwitch (k, down); };
    addAndMakeVisible (*key);

    if (labelRight)
        legends_.push_back ({ label, { c.x + kKeyD * 0.5f + 5.0f, c.y - 5.0f, 70.0f, 10.0f }, juce::Justification::centredLeft, 7.0f, zoom_ });
    else
        legends_.push_back ({ label, { c.x - 40.0f, c.y - kKeyD * 0.5f - 12.0f, 80.0f, 10.0f }, juce::Justification::centred, 7.0f, zoom_ });

    if (led >= 0) ledKeys_.push_back ({ key.get(), led });
    roundKeys_.push_back (std::move (key));
    return *roundKeys_.back();
}

FlatKey& PanelView::addFlat (int code, juce::Rectangle<int> bounds, const juce::String& label)
{
    auto key = std::make_unique<FlatKey> (code);
    place (*key, bounds, zoom_);
    key->onPress = [this] (int k, bool down) { if (onSwitch) onSwitch (k, down); };
    addAndMakeVisible (*key);
    legends_.push_back ({ label, bounds.toFloat().withY (float (bounds.getY()) - 12.0f).withHeight (10.0f).expanded (10.0f, 0.0f),
                          juce::Justification::centred, 7.0f, zoom_ });
    flatKeys_.push_back (std::move (key));
    return *flatKeys_.back();
}

void PanelView::place (juce::Component& c, juce::Rectangle<int> bounds, const juce::AffineTransform& t)
{
    // The control keeps its original size and is drawn through the zoom: everything it paints
    // (strokes, fonts) scales with it, and mouse positions are mapped back by JUCE.
    c.setBounds (bounds);
    c.setTransform (t);
}

void PanelView::setLeds (std::uint16_t leds)
{
    for (auto& [key, bit] : ledKeys_) key->setLed ((leds >> bit) & 1);
}

void PanelView::setOctave (int lowest)
{
    keyboard_.setLowestNote (lowest);
    repaint (kPlatform.toNearestInt());
}

// ===========================================================================
void PanelView::paint (juce::Graphics& g)
{
    const auto b = getLocalBounds().toFloat();

    // ---- chassis ----
    g.fillAll (juce::Colour (0xff141416));
    const auto body = b.reduced (2.0f);
    // Only the top corners are rounded: the bottom edge meets the keyboard bed squarely.
    const auto topRounded = [] (juce::Rectangle<float> r)
    {
        juce::Path p;
        p.addRoundedRectangle (r.getX(), r.getY(), r.getWidth(), r.getHeight(), 14.0f, 14.0f, true, true, false, false);
        return p;
    };
    const auto chassis = topRounded (body.withHeight (310.0f));
    g.setGradientFill (juce::ColourGradient (colours::chassisTop, 0.0f, 0.0f, colours::chassisBottom, 0.0f, 300.0f, false));
    g.fillPath (chassis);
    g.setTiledImageFill (texture_, 0, 0, 1.0f);
    g.fillPath (chassis);
    g.setColour (juce::Colour (0x26ffffff));
    g.strokePath (topRounded (body.withHeight (310.0f).reduced (0.5f)), juce::PathStrokeType (1.0f));

    // Grooved band above the keyboard.
    for (int i = 0; i < 5; ++i)
    {
        const float y = 288.0f + float (i) * 4.0f;
        g.setColour (juce::Colour (0x60000000));
        g.drawLine (6.0f, y, b.getRight() - 6.0f, y, 1.2f);
        g.setColour (juce::Colour (0x18ffffff));
        g.drawLine (6.0f, y + 1.3f, b.getRight() - 6.0f, y + 1.3f, 0.8f);
    }

    // ---- lower section ----
    // Keyboard bed.
    g.setColour (juce::Colour (0xff0b0b0c));
    g.fillRect (juce::Rectangle<float> (body.getX(), kLowerTop, body.getWidth(), kLipBottom - kLowerTop));

    // Vertical shading of the cheeks, the joystick platform and the lip under the keys: the same
    // painted metal as the upper panel (same grey), flat, darkening at the bottom where it rolls
    // under the case.
    const auto cheekShade = [] (juce::Rectangle<float> r)
    {
        juce::ColourGradient shade (juce::Colour (0xff27282c), 0.0f, r.getY(), juce::Colour (0xff060607), 0.0f, r.getBottom(), false);
        shade.addColour (0.06, colours::chassisTop);
        shade.addColour (0.82, juce::Colour (0xff2a2b2f));
        shade.addColour (0.93, juce::Colour (0xff18191b));
        return shade;
    };
    // Front lip under the keys (from the joystick platform to the right cheek): the bottom of the
    // same face as the platform and the cheeks, shaded with the same gradient over the same
    // height, so that it rolls under the case identically and joins the platform seamlessly.
    {
        const float lipLeft = kPlatform.getRight();
        const auto lip = juce::Rectangle<float> (lipLeft, kLipTop, body.getRight() - kCheekW - lipLeft, kLipBottom - kLipTop);
        g.setGradientFill (cheekShade (lip.withTop (kLowerTop)));
        g.fillRect (lip);
        g.setTiledImageFill (texture_, 0, 0, 1.0f);
        g.fillRect (lip);
    }

    // Shadow cast by the overhanging upper panel.
    g.setGradientFill (juce::ColourGradient (juce::Colour (0xa0000000), 0.0f, kLowerTop, juce::Colour (0x00000000), 0.0f, kLowerTop + 9.0f, false));
    g.fillRect (juce::Rectangle<float> (body.getX(), kLowerTop, body.getWidth(), 9.0f));

    // End cheeks: flat slabs a shade lighter than the case, outlined by a dark rounded edge.
    // Small radius at the top, a large one at the bottom outer corner where the slab rolls
    // under the case; the face darkens towards the bottom as it turns away from the light.
    const auto cheekPath = [] (juce::Rectangle<float> r, bool left)
    {
        constexpr float top = 3.0f, bottom = 14.0f;
        const float rTL = top, rTR = top, rBL = left ? bottom : 1.0f, rBR = left ? 1.0f : bottom;
        juce::Path p;
        p.startNewSubPath (r.getX() + rTL, r.getY());
        p.lineTo (r.getRight() - rTR, r.getY());
        p.quadraticTo (r.getRight(), r.getY(), r.getRight(), r.getY() + rTR);
        p.lineTo (r.getRight(), r.getBottom() - rBR);
        p.quadraticTo (r.getRight(), r.getBottom(), r.getRight() - rBR, r.getBottom());
        p.lineTo (r.getX() + rBL, r.getBottom());
        p.quadraticTo (r.getX(), r.getBottom(), r.getX(), r.getBottom() - rBL);
        p.lineTo (r.getX(), r.getY() + rTL);
        p.quadraticTo (r.getX(), r.getY(), r.getX() + rTL, r.getY());
        p.closeSubPath();
        return p;
    };
    const auto paintCheek = [&] (juce::Rectangle<float> r, bool left)
    {
        const auto face = cheekPath (r, left);
        g.setGradientFill (cheekShade (r));
        g.fillPath (face);
        g.setTiledImageFill (texture_, 0, 0, 1.0f);
        g.fillPath (face);
        // Soft highlight just inside the edge, then the dark outline.
        g.setColour (juce::Colour (0x16ffffff));
        g.strokePath (cheekPath (r.reduced (2.0f), left), juce::PathStrokeType (1.0f));
        g.setColour (juce::Colour (0xff050506));
        g.strokePath (cheekPath (r.reduced (0.75f), left), juce::PathStrokeType (1.5f));
    };
    const float cheekH = kLipBottom - kLowerTop;
    paintCheek (juce::Rectangle<float> (body.getX(), kLowerTop, kCheekW, cheekH), true);
    paintCheek (juce::Rectangle<float> (body.getRight() - kCheekW, kLowerTop, kCheekW, cheekH), false);

    // Left platform (joystick): a flat face like the cheeks, separated from the left cheek by a
    // thin seam. It goes down to the bottom of the case and rolls under there with exactly the
    // same shading as the cheeks.
    g.setGradientFill (cheekShade (kPlatform));
    g.fillRect (kPlatform);
    g.setTiledImageFill (texture_, 0, 0, 1.0f);
    g.fillRect (kPlatform);
    g.setColour (juce::Colour (0xff050506));
    g.fillRect (kPlatform.withHeight (1.5f));                           // meets the grooved band
    g.setColour (juce::Colour (0x16ffffff));
    g.fillRect (juce::Rectangle<float> (kPlatform.getX() + 1.0f, kPlatform.getY() + 1.5f, 1.0f, kPlatform.getHeight() - 1.5f));

    // Octave range: three LEDs between the octave keys.
    for (int i = 0; i < 3; ++i)
    {
        const juce::Rectangle<float> led (144.0f + float (i) * 9.0f, 489.0f, 6.0f, 6.0f);
        const bool on = keyboard_.getLowestNote() == KeyboardView::kLowest + 12 * i;
        g.setColour (on ? colours::ledOn : colours::ledOff);
        g.fillEllipse (led);
    }
    g.setColour (colours::legend);
    g.setFont (legendFont (9.0f));
    g.drawText (juce::String::charToString (juce::juce_wchar (0x2212)), octaveDown_.getBounds().toFloat().translated (0.0f, 13.0f), juce::Justification::centred);
    g.drawText ("+", octaveUp_.getBounds().toFloat().translated (0.0f, 13.0f), juce::Justification::centred);

    // ---- LCD window: black bezel with a bevel (original layout, zoomed) ----
    {
        juce::Graphics::ScopedSaveState zoomed (g);
        g.addTransform (kZoomLcd);
        g.setColour (juce::Colour (0x80000000));
        g.fillRoundedRectangle (kLcdWindow.translated (0.0f, 2.0f), 5.0f);
        g.setGradientFill (juce::ColourGradient (juce::Colour (0xff08090a), kLcdWindow.getX(), kLcdWindow.getY(),
                                                 juce::Colour (0xff141518), kLcdWindow.getX(), kLcdWindow.getBottom(), false));
        g.fillRoundedRectangle (kLcdWindow, 5.0f);
        g.setColour (juce::Colour (0x30ffffff));
        g.drawRoundedRectangle (kLcdWindow.reduced (0.5f), 5.0f, 1.0f);
        // Recess around the LCD glass.
        const auto glass = lcd_.getBounds().toFloat();
        g.setColour (juce::Colour (0xff000000));
        g.fillRect (glass.expanded (4.0f));
        g.setColour (juce::Colour (0x24ffffff));
        g.drawRect (glass.expanded (4.5f), 0.8f);
        // UP / DOWN arrows.
        {
            juce::Path up, down;
            up.addTriangle (529.0f, 165.0f, 533.0f, 157.0f, 537.0f, 165.0f);
            down.addTriangle (529.0f, 201.0f, 533.0f, 209.0f, 537.0f, 201.0f);
            g.setColour (colours::legend);
            g.strokePath (up, juce::PathStrokeType (0.8f));
            g.strokePath (down, juce::PathStrokeType (0.8f));
        }
    }

    // ---- SEQ bracket next to REC / START/STOP ----
    {
        juce::Graphics::ScopedSaveState zoomed (g);
        g.addTransform (kZoomRight);
        g.setColour (colours::legend);
        g.drawLine (1290.0f, 212.0f, 1300.0f, 212.0f, 0.8f);
        g.drawLine (1300.0f, 212.0f, 1300.0f, 245.0f, 0.8f);
        g.drawLine (1288.0f, 245.0f, 1300.0f, 245.0f, 0.8f);
        g.drawLine (1300.0f, 228.5f, 1306.0f, 228.5f, 0.8f);
        g.setFont (legendFont (7.0f));
        g.drawText ("SEQ", juce::Rectangle<float> (1308.0f, 224.0f, 30.0f, 10.0f), juce::Justification::centredLeft);
    }

    // ---- legends ----
    for (const auto& l : legends_)
    {
        juce::Graphics::ScopedSaveState zoomed (g);
        g.addTransform (l.zoom);
        g.setColour (colours::legend);
        g.setFont (legendFont (l.size));
        if (l.text.containsChar ('\n'))
            g.drawFittedText (l.text, l.area.toNearestInt(), l.just, 2, 1.0f);
        else
            g.drawText (l.text, l.area, l.just, false);
    }

    paintLogo (g);
}

juce::Path PanelView::logoLettering()
{
    const float right = kLogoRight;                   // right edge of the block
    // Proportions measured on the reference lettering: stroke = 0.2 h, rounded shoulders only
    // where a diagonal meets a straight stroke, square stroke ends. The "A" and the "0" are drawn
    // with the same stroke; their counters are holes (even-odd filling).
    const float h = kLetteringHeight, y0 = kLogoTop;
    const float stroke = h * 0.20f;
    const float zW = h * 0.86f, aW = h * 0.92f, oW = h * 0.74f, gap = h * 0.10f;
    const float x0 = right - (zW + gap + aW + gap + oW);

    // "Z": the diagonal joins the top bar and the bottom bar; its two edges are parallel,
    // `dd` apart horizontally, for a perpendicular thickness of 0.92 stroke. The two rounded
    // shoulders are built on corners pushed outwards by `ext`, so that after rounding both
    // bars span exactly 0..zW (the top bar is not shortened on the right, nor the bottom bar
    // on the left).
    const float sharp = 0.7f, shoulder = stroke * 1.05f;
    const auto makeZ = [&] (float ext)
    {
        const float span = zW + 2.0f * ext;          // corner to corner, along the bars
        float dd = stroke;
        for (int i = 0; i < 30; ++i)
            dd = 0.92f * stroke * std::sqrt (h * h + (span - dd) * (span - dd)) / h;
        const auto outer = [&] (float y) { return zW + ext - (span - dd) * y / h; };    // lower right edge
        const auto inner = [&] (float y) { return -ext + (span - dd) * (1.0f - y / h); }; // upper left edge
        return std::vector<std::pair<juce::Point<float>, float>> {
            { { 0.0f, 0.0f }, sharp },                    { { zW + ext, 0.0f }, shoulder },
            { { outer (h - stroke), h - stroke }, 0.4f }, { { zW, h - stroke }, sharp },
            { { zW, h }, sharp },                         { { -ext, h }, shoulder },
            { { inner (stroke), stroke }, 0.4f },         { { 0.0f, stroke }, sharp },
        };
    };
    // Rightmost point of the rounded top right shoulder (quadratic from the cut points, control = corner).
    const auto shoulderRight = [&] (const std::vector<std::pair<juce::Point<float>, float>>& pts)
    {
        const auto prev = pts[0].first, cur = pts[1].first, next = pts[2].first;
        const float r = juce::jmin (pts[1].second, prev.getDistanceFrom (cur) * 0.5f, cur.getDistanceFrom (next) * 0.5f);
        const auto a = cur + (prev - cur) * (r / prev.getDistanceFrom (cur));
        const auto b = cur + (next - cur) * (r / cur.getDistanceFrom (next));
        float best = 0.0f;
        for (int k = 0; k <= 64; ++k)
        {
            const float t = float (k) / 64.0f;
            best = juce::jmax (best, (1 - t) * (1 - t) * a.x + 2 * t * (1 - t) * cur.x + t * t * b.x);
        }
        return best;
    };
    float ext = 0.0f;
    for (int i = 0; i < 20; ++i) ext += zW - shoulderRight (makeZ (ext));
    const auto zShape = makeZ (ext);

    // "A": two legs of the same slope joined by a flat, rounded top, and a crossbar. `inner`
    // is the distance from the axis to the inner edge of a leg (0 at the top of the counter).
    const float cx = aW * 0.5f, topHalf = h * 0.13f, slope = (cx - topHalf) / h;
    const float legW = 0.92f * stroke * std::sqrt (1.0f + slope * slope);
    const auto inner = [&] (float y) { return topHalf + slope * y - legW; };
    const float barTop = h * 0.59f, barBottom = h * 0.76f, counterTop = (legW - topHalf) / slope;
    const std::vector<std::pair<juce::Point<float>, float>> aShape {
        { { 0.0f, h }, sharp },                      { { cx - topHalf, 0.0f }, stroke * 0.6f },
        { { cx + topHalf, 0.0f }, stroke * 0.6f },   { { aW, h }, sharp },
        { { aW - legW, h }, sharp },                 { { cx + inner (barBottom), barBottom }, 0.4f },
        { { cx - inner (barBottom), barBottom }, 0.4f }, { { legW, h }, sharp },
    };
    const std::vector<std::pair<juce::Point<float>, float>> aCounter {
        { { cx, counterTop }, 0.4f }, { { cx + inner (barTop), barTop }, 0.4f }, { { cx - inner (barTop), barTop }, 0.4f },
    };

    auto roundedPolygon = [] (const std::vector<std::pair<juce::Point<float>, float>>& pts, juce::Point<float> origin)
    {
        juce::Path path;
        const size_t n = pts.size();
        for (size_t i = 0; i < n; ++i)
        {
            const auto prev = pts[(i + n - 1) % n].first, cur = pts[i].first, next = pts[(i + 1) % n].first;
            const float r = juce::jmin (pts[i].second, prev.getDistanceFrom (cur) * 0.5f, cur.getDistanceFrom (next) * 0.5f);
            const auto a = cur + (prev - cur) * (r / prev.getDistanceFrom (cur));
            const auto b = cur + (next - cur) * (r / cur.getDistanceFrom (next));
            if (i == 0) path.startNewSubPath (a + origin);
            else path.lineTo (a + origin);
            path.quadraticTo (cur + origin, b + origin);
        }
        path.closeSubPath();
        return path;
    };

    juce::Path logo;
    logo.addPath (roundedPolygon (zShape, { x0, y0 }));
    logo.addPath (roundedPolygon (aShape, { x0 + zW + gap, y0 }));
    logo.addPath (roundedPolygon (aCounter, { x0 + zW + gap, y0 }));
    const juce::Rectangle<float> zero (right - oW, y0, oW, h);
    logo.addRoundedRectangle (zero, h * 0.27f);
    logo.addRoundedRectangle (zero.reduced (stroke), h * 0.10f);
    logo.setUsingNonZeroWinding (false);
    return logo;
}

void PanelView::paintLogo (juce::Graphics& g)
{
    // Logo block in the top right corner: solid light grey "ZA0", the description
    // strip (grey / blue / white) and the feature list. Nothing else is printed there.
    const float right = kLogoRight, y0 = kLogoTop, h = kLetteringHeight;
    const auto logo = logoLettering();

    // Silk-screened light grey: the same ink as the grey part of the strip below.
    const juce::Colour grey (0xffb2b6bd);
    g.setColour (grey);
    g.fillPath (logo);

    // Strip, as wide as the lettering: grey band with white text, then a blue and a white square
    // (exact extent of the curves: Path::getBounds includes the control points).
    float zLeft = right;
    for (juce::PathFlatteningIterator it (logo, {}, 0.01f); it.next();) zLeft = juce::jmin (zLeft, it.x2);
    const auto font = legendFont (8.0f);
    const float indent = 6.0f;
    juce::GlyphArrangement text;
    text.addLineOfText (font, "MUSIC WORKSTATION", 0.0f, 0.0f);
    const float stripH = 17.0f, sq = 22.0f;
    const float stripW = right - zLeft;
    const juce::Rectangle<float> strip (zLeft, y0 + h + 16.0f, stripW, stripH);
    g.setColour (juce::Colour (0xffdfe6ee));
    g.fillRect (strip.withLeft (strip.getRight() - sq));
    g.setColour (juce::Colour (0xff5a96e0));
    g.fillRect (strip.withLeft (strip.getRight() - 2.0f * sq).withWidth (sq));
    const auto band = strip.withWidth (stripW - 2.0f * sq);
    g.setColour (grey);
    g.fillRect (band);
    g.setColour (juce::Colour (0xfff7f8fa));
    text.moveRangeOfGlyphs (0, -1, band.getX() + indent, band.getCentreY() + (font.getAscent() - font.getDescent()) * 0.5f);
    text.draw (g);

    g.setColour (colours::legend);
    g.setFont (legendFont (6.5f));
    const char* lines[] = { "AI SYNTHESIS SYSTEM", "VARIABLE DIGITAL FILTER", "MULTI DIGITAL EFFECTS", "8 TRACK SEQUENCER" };
    for (int i = 0; i < 4; ++i)
        g.drawText (lines[i], juce::Rectangle<float> (right - stripW, strip.getBottom() + 9.0f + 9.0f * float (i), stripW, 8.0f),
                    juce::Justification::centredRight);
}

} // namespace za0::ui
