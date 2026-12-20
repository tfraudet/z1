// SPDX-License-Identifier: MIT
#include "ui/PanelView.h"

#include "machine/M1Machine.h"
#include "machine/Panel.h"

namespace z1::ui {

namespace {
using machine::switchCode;
namespace m = machine;

constexpr float kKeyD = 17.0f;                         // round key diameter
const juce::Rectangle<float> kLcdWindow { 440, 124, 640, 140 };
const juce::Rectangle<float> kPlatform { 14, 316, 282, 212 };
const juce::Rectangle<int> kKeyboard { 304, 318, 1122, 210 };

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
    masterVolume_.setBounds (160, 132, 30, 112);
    masterVolume_.onChange = [this] (float v) { if (onMasterVolume) onMasterVolume (v); };
    masterVolume_.onDragStart = [this] { masterDragging_ = true; if (onMasterGestureStart) onMasterGestureStart(); };
    masterVolume_.onDragEnd = [this] { masterDragging_ = false; if (onMasterGestureEnd) onMasterGestureEnd(); };
    legends_.push_back ({ "MASTER\nVOLUME", { 135, 104, 80, 22 }, juce::Justification::centredBottom, 8.0f });

    addAndMakeVisible (systemKey_);
    systemKey_.setBounds (52, 48, 34, 12);
    systemKey_.onPress = [this] (int, bool down) { if (! down && onSystem) onSystem(); };
    legends_.push_back ({ "SYSTEM", { 40, 34, 58, 10 }, juce::Justification::centred, 7.0f });

    // ---- mode keys: two columns, LED on the left of each key ----
    const struct { const char* name; const char* label; int led; int col, row; } modes[] = {
        { "int", "INT", m::LedInt, 0, 0 },        { "card", "CARD", -1, 1, 0 },
        { "combi", "COMBI", m::LedCombi, 0, 1 },  { "edit-combi", "EDIT COMBI", m::LedEditCombi, 1, 1 },
        { "prog", "PROG", m::LedProg, 0, 2 },     { "edit-prog", "EDIT PROG", m::LedEditProg, 1, 2 },
        { "seq", "SEQ", m::LedSeq, 0, 3 },        { "global", "GLOBAL", m::LedGlobal, 1, 3 },
    };
    for (const auto& k : modes)
        addRound (switchCode (k.name), k.led, { 356.0f + 52.0f * float (k.col), 150.0f + 33.0f * float (k.row) }, k.label);

    // ---- LCD window ----
    addAndMakeVisible (value_);
    value_.setBounds (452, 146, 26, 108);
    value_.setValue (0.0f);
    value_.onChange = [this] (float v) { if (onAdc) onAdc (m::M1Machine::AdcValue, juce::roundToInt (v * 255.0f)); };
    legends_.push_back ({ "VALUE", { 445, 130, 40, 10 }, juce::Justification::centred, 7.0f });

    addFlat (switchCode ("up"), { 488, 152, 36, 18 }, "UP");
    addFlat (switchCode ("down"), { 488, 196, 36, 18 }, "DOWN");

    addAndMakeVisible (lcd_);
    lcd_.setBounds (546, 138, 466, 66);

    const char* cursor[] = { "a", "b", "c", "d", "e", "f", "g", "h" };
    for (int i = 0; i < 8; ++i)
    {
        const int w = 466 / 8;
        addFlat (switchCode (cursor[i]), { 546 + i * w + 3, 228, w - 6, 12 }, juce::String::charToString (juce::juce_wchar ('A' + i)));
    }
    legends_.push_back ({ "CURSOR POSITION", { 546, 244, 466, 10 }, juce::Justification::centred, 7.0f });

    addFlat (switchCode ("page+"), { 1026, 152, 42, 18 }, "PAGE +");
    addFlat (switchCode ("page-"), { 1026, 196, 42, 18 }, "PAGE " + juce::String::charToString (juce::juce_wchar (0x2212)));

    // ---- numeric pad, BANK HOLD, COMPARE ----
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
    cardSlot_.setBounds (1096, 52, 104, 26);
    cardSlot_.onClick = [this] { if (onCardSlot) onCardSlot(); };

    // ---- joystick and octave keys on the left platform ----
    addAndMakeVisible (joystick_);
    joystick_.setBounds (70, 336, 170, 128);
    joystick_.onMove = [this] (float x, float y)
    {
        if (! onAdc) return;
        onAdc (m::M1Machine::AdcPitch, juce::jlimit (0, 255, juce::roundToInt ((x + 1.0f) * 127.5f)));
        onAdc (m::M1Machine::AdcModulation, juce::jlimit (0, 255, juce::roundToInt ((y + 1.0f) * 127.5f)));
    };

    addAndMakeVisible (octaveDown_);
    addAndMakeVisible (octaveUp_);
    octaveDown_.setBounds (92, 494, 34, 13);
    octaveUp_.setBounds (184, 494, 34, 13);
    octaveDown_.onPress = [this] (int, bool down) { if (down) setOctave (keyboard_.getLowestNote() - 12); };
    octaveUp_.onPress = [this] (int, bool down) { if (down) setOctave (keyboard_.getLowestNote() + 12); };
    legends_.push_back ({ "OCTAVE", { 105, 474, 100, 10 }, juce::Justification::centred, 7.0f });

    // ---- keyboard ----
    addAndMakeVisible (keyboard_);
    keyboard_.setBounds (kKeyboard);
    keyboard_.onNote = [this] (int note, int velocity) { if (onNote) onNote (note, velocity); };
    keyboard_.onAftertouch = [this] (float a) { if (onAdc) onAdc (m::M1Machine::AdcAftertouch, juce::roundToInt (a * 255.0f)); };
}

RoundKey& PanelView::addRound (int code, int led, juce::Point<float> c, const juce::String& label, bool labelRight)
{
    auto key = std::make_unique<RoundKey> (code, led >= 0);
    const float w = led >= 0 ? kKeyD / 0.62f : kKeyD + 4.0f;
    // Keys with an LED extend to the left of the key centre.
    const float right = c.x + kKeyD * 0.5f + (led >= 0 ? 0.0f : 2.0f);
    key->setBounds (juce::Rectangle<float> (right - w, c.y - kKeyD * 0.5f - 1.0f, w, kKeyD + 2.0f).getSmallestIntegerContainer());
    key->onPress = [this] (int k, bool down) { if (onSwitch) onSwitch (k, down); };
    addAndMakeVisible (*key);

    if (labelRight)
        legends_.push_back ({ label, { c.x + kKeyD * 0.5f + 5.0f, c.y - 5.0f, 70.0f, 10.0f }, juce::Justification::centredLeft, 7.0f });
    else
        legends_.push_back ({ label, { c.x - 40.0f, c.y - kKeyD * 0.5f - 12.0f, 80.0f, 10.0f }, juce::Justification::centred, 7.0f });

    if (led >= 0) ledKeys_.push_back ({ key.get(), led });
    roundKeys_.push_back (std::move (key));
    return *roundKeys_.back();
}

FlatKey& PanelView::addFlat (int code, juce::Rectangle<int> bounds, const juce::String& label)
{
    auto key = std::make_unique<FlatKey> (code);
    key->setBounds (bounds);
    key->onPress = [this] (int k, bool down) { if (onSwitch) onSwitch (k, down); };
    addAndMakeVisible (*key);
    legends_.push_back ({ label, bounds.toFloat().withY (float (bounds.getY()) - 12.0f).withHeight (10.0f).expanded (10.0f, 0.0f),
                          juce::Justification::centred, 7.0f });
    flatKeys_.push_back (std::move (key));
    return *flatKeys_.back();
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
    g.setGradientFill (juce::ColourGradient (colours::chassisTop, 0.0f, 0.0f, colours::chassisBottom, 0.0f, 300.0f, false));
    g.fillRoundedRectangle (body.withHeight (310.0f), 14.0f);
    g.setTiledImageFill (texture_, 0, 0, 1.0f);
    g.fillRoundedRectangle (body.withHeight (310.0f), 14.0f);
    g.setColour (juce::Colour (0x26ffffff));
    g.drawRoundedRectangle (body.withHeight (310.0f).reduced (0.5f), 14.0f, 1.0f);

    // Grooved band above the keyboard.
    for (int i = 0; i < 5; ++i)
    {
        const float y = 288.0f + float (i) * 4.0f;
        g.setColour (juce::Colour (0x60000000));
        g.drawLine (6.0f, y, b.getRight() - 6.0f, y, 1.2f);
        g.setColour (juce::Colour (0x18ffffff));
        g.drawLine (6.0f, y + 1.3f, b.getRight() - 6.0f, y + 1.3f, 0.8f);
    }

    // Keyboard bed and end cheek.
    g.setColour (juce::Colour (0xff0b0b0c));
    g.fillRect (juce::Rectangle<float> (0.0f, 310.0f, b.getWidth(), b.getHeight() - 310.0f));
    g.setGradientFill (juce::ColourGradient (juce::Colour (0xff27282b), 0.0f, 312.0f, juce::Colour (0xff17181a), 0.0f, b.getBottom(), false));
    g.fillRoundedRectangle (juce::Rectangle<float> (float (kKeyboard.getRight()) + 2.0f, 312.0f, b.getRight() - float (kKeyboard.getRight()) - 4.0f, 222.0f), 4.0f);

    // Left platform (joystick).
    g.setGradientFill (juce::ColourGradient (juce::Colour (0xff2b2c30), kPlatform.getX(), kPlatform.getY(),
                                             juce::Colour (0xff18191c), kPlatform.getX(), kPlatform.getBottom(), false));
    g.fillRoundedRectangle (kPlatform, 6.0f);
    g.setTiledImageFill (texture_, 0, 0, 1.0f);
    g.fillRoundedRectangle (kPlatform, 6.0f);
    g.setColour (juce::Colour (0x22ffffff));
    g.drawRoundedRectangle (kPlatform.reduced (0.5f), 6.0f, 1.0f);

    // Octave range: three LEDs between the octave keys.
    for (int i = 0; i < 3; ++i)
    {
        const juce::Rectangle<float> led (144.0f + float (i) * 9.0f, 497.0f, 6.0f, 6.0f);
        const bool on = keyboard_.getLowestNote() == KeyboardView::kLowest + 12 * i;
        g.setColour (on ? colours::ledOn : colours::ledOff);
        g.fillEllipse (led);
    }
    g.setColour (colours::legend);
    g.setFont (legendFont (9.0f));
    g.drawText (juce::String::charToString (juce::juce_wchar (0x2212)), octaveDown_.getBounds().toFloat().translated (0.0f, 13.0f), juce::Justification::centred);
    g.drawText ("+", octaveUp_.getBounds().toFloat().translated (0.0f, 13.0f), juce::Justification::centred);

    // ---- LCD window: black bezel with a bevel ----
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

    // ---- SEQ bracket next to REC / START/STOP ----
    g.setColour (colours::legend);
    g.drawLine (1290.0f, 212.0f, 1300.0f, 212.0f, 0.8f);
    g.drawLine (1300.0f, 212.0f, 1300.0f, 245.0f, 0.8f);
    g.drawLine (1288.0f, 245.0f, 1300.0f, 245.0f, 0.8f);
    g.drawLine (1300.0f, 228.5f, 1306.0f, 228.5f, 0.8f);
    g.setFont (legendFont (7.0f));
    g.drawText ("SEQ", juce::Rectangle<float> (1308.0f, 224.0f, 30.0f, 10.0f), juce::Justification::centredLeft);

    // ---- legends ----
    for (const auto& l : legends_)
    {
        g.setColour (colours::legend);
        g.setFont (legendFont (l.size));
        if (l.text.containsChar ('\n'))
            g.drawFittedText (l.text, l.area.toNearestInt(), l.just, 2, 1.0f);
        else
            g.drawText (l.text, l.area, l.just, false);
    }

    paintLogo (g);
}

void PanelView::paintLogo (juce::Graphics& g) const
{
    // "Z1" in hollow block letters. Nothing is drawn where the original maker's logo was.
    const float x0 = 1300.0f, y0 = 112.0f, h = 70.0f, stroke = 13.0f;
    juce::Path z;
    z.startNewSubPath (x0, y0);
    z.lineTo (x0 + 52.0f, y0);
    z.lineTo (x0 + 52.0f, y0 + stroke);
    z.lineTo (x0 + 52.0f - 37.0f, y0 + h - stroke);
    z.lineTo (x0 + 52.0f, y0 + h - stroke);
    z.lineTo (x0 + 52.0f, y0 + h);
    z.lineTo (x0, y0 + h);
    z.lineTo (x0, y0 + h - stroke);
    z.lineTo (x0 + 37.0f, y0 + stroke);
    z.lineTo (x0, y0 + stroke);
    z.closeSubPath();

    const float x1 = x0 + 66.0f;
    juce::Path one;
    one.startNewSubPath (x1, y0 + 10.0f);
    one.lineTo (x1 + 14.0f, y0);
    one.lineTo (x1 + 14.0f + stroke, y0);
    one.lineTo (x1 + 14.0f + stroke, y0 + h);
    one.lineTo (x1 + 14.0f, y0 + h);
    one.lineTo (x1 + 14.0f, y0 + 16.0f);
    one.lineTo (x1, y0 + 22.0f);
    one.closeSubPath();

    juce::Path logo;
    logo.addPath (z);
    logo.addPath (one);
    logo = logo.createPathWithRoundedCorners (2.5f);

    g.setGradientFill (juce::ColourGradient (juce::Colour (0xff3a3b40), x0, y0, juce::Colour (0xff222327), x0, y0 + h, false));
    g.fillPath (logo);
    g.setColour (juce::Colour (0xffb8b9bc));
    g.strokePath (logo, juce::PathStrokeType (1.6f, juce::PathStrokeType::curved));

    // Light strip with the model description and a blue square.
    const juce::Rectangle<float> strip (1290.0f, 196.0f, 132.0f, 14.0f);
    g.setColour (juce::Colour (0xffc9ccd2));
    g.fillRect (strip);
    g.setColour (juce::Colour (0xff3d7fd0));
    g.fillRect (strip.withLeft (strip.getRight() - 14.0f).reduced (0.0f, 0.0f));
    g.setColour (juce::Colour (0xff23252a));
    g.setFont (legendFont (7.5f));
    g.drawText ("MUSIC WORKSTATION", strip.withTrimmedRight (16.0f).withTrimmedLeft (4.0f), juce::Justification::centredLeft);

    g.setColour (colours::legendDim);
    g.setFont (legendFont (6.5f));
    const char* lines[] = { "PCM SYNTHESIS", "DIGITAL FILTER", "MULTI DIGITAL EFFECTS", "8 TRACK SEQUENCER" };
    for (int i = 0; i < 4; ++i)
        g.drawText (lines[i], juce::Rectangle<float> (1290.0f, 218.0f + 9.0f * float (i), 132.0f, 8.0f), juce::Justification::centredRight);
}

} // namespace z1::ui
