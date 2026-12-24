// SPDX-License-Identifier: MIT
#include "ui/AboutBox.h"

#include "ui/PanelControls.h"
#include "ui/PanelView.h"

namespace za0::ui {

namespace {
const juce::Colour kText { 0xffe6e7ea };
const juce::Colour kDim { 0xff9a9ca2 };
const juce::Colour kAccent { 0xff5a96e0 };      // blue square of the logo strip
const char* const kUrl = "https://github.com/tfraudet/za0";
} // namespace

AboutBox::AboutBox (const Info& info)
    : info_ (info), link_ ("github.com/tfraudet/za0", juce::URL (kUrl))
{
    setWantsKeyboardFocus (true);
    link_.setFont (juce::Font (juce::FontOptions (14.0f)), false, juce::Justification::centredLeft);
    link_.setColour (juce::HyperlinkButton::textColourId, kAccent);
    addAndMakeVisible (link_);
    ok_.onClick = [this] { close(); };
    addAndMakeVisible (ok_);
}

juce::Rectangle<float> AboutBox::card() const
{
    return getLocalBounds().toFloat().withSizeKeepingCentre (float (kCardWidth), float (kCardHeight));
}

void AboutBox::resized()
{
    const auto c = card();
    link_.setBounds (juce::Rectangle<float> (c.getX() + 32.0f, c.getY() + 236.0f, 200.0f, 20.0f).toNearestInt());
    ok_.setBounds (juce::Rectangle<float> (c.getRight() - 112.0f, c.getBottom() - 48.0f, 88.0f, 28.0f).toNearestInt());
}

void AboutBox::paint (juce::Graphics& g)
{
    g.fillAll (juce::Colours::black.withAlpha (0.55f));

    const auto c = card();
    juce::DropShadow (juce::Colours::black.withAlpha (0.6f), 24, { 0, 8 }).drawForRectangle (g, c.toNearestInt());
    g.setGradientFill (juce::ColourGradient (colours::chassisTop, c.getX(), c.getY(),
                                             colours::chassisBottom, c.getX(), c.getBottom(), false));
    g.fillRoundedRectangle (c, 10.0f);
    g.setColour (juce::Colour (0xff4a4c52));
    g.drawRoundedRectangle (c.reduced (0.5f), 10.0f, 1.0f);

    // The logo block of the panel, on the right of the card.
    {
        juce::Graphics::ScopedSaveState state (g);
        const float scale = 1.0f;
        g.addTransform (juce::AffineTransform::translation (-PanelView::kLogoRight, -PanelView::kLogoTop)
                            .scaled (scale)
                            .translated (c.getRight() - 32.0f, c.getY() + 30.0f));
        PanelView::paintLogo (g);
    }

    const float x = c.getX() + 32.0f, w = c.getWidth() - 64.0f - 170.0f;
    float y = c.getY() + 34.0f;
    // One paragraph at `y`, wrapped on as many lines as needed (or squeezed on one line).
    const auto line = [&] (const juce::String& text, float size, juce::Colour colour, bool bold, float gap, bool oneLine = false)
    {
        g.setColour (colour);
        g.setFont (juce::Font (juce::FontOptions (size, bold ? juce::Font::bold : juce::Font::plain)));
        juce::GlyphArrangement ga;
        ga.addJustifiedText (g.getCurrentFont(), text, x, 0.0f, w, juce::Justification::topLeft);
        const int lines = oneLine ? 1 : juce::jmax (1, juce::roundToInt (ga.getBoundingBox (0, -1, true).getHeight() / g.getCurrentFont().getHeight()));
        const float hgt = g.getCurrentFont().getHeight() * float (lines);
        g.drawFittedText (text, juce::Rectangle<float> (x, y, w, hgt + 2.0f).toNearestInt(), juce::Justification::topLeft, lines, 0.75f);
        y += hgt + gap;
    };

    line ("ZA0 Music Workstation", 26.0f, kText, true, 2.0f, true);
    line ("Version " + info_.version + (info_.format.isNotEmpty() ? juce::String (juce::CharPointer_UTF8 ("  \xc2\xb7  ")) + info_.format : juce::String()),
          14.0f, kDim, false, 16.0f, true);
    line ("Low-level emulator of the Korg M1 (1988): the original firmware runs on an emulated "
          "NEC V50 CPU, and the sound chips are modelled from its register writes.", 14.0f, kText, false, 14.0f);
    line (info_.firmware, 13.0f, kText, false, 3.0f, true);
    line ("ROM folder: " + info_.romFolder, 13.0f, kDim, false, 0.0f, true);

    // Licence, the link (a component, below it), then the trademark notice at the bottom.
    y = c.getY() + 214.0f;
    line ("Open source under the MIT licence. Built with JUCE (AGPLv3 or commercial licence).", 12.0f, kDim, false, 0.0f);

    g.setColour (juce::Colour (0xff3c3e44));
    g.drawHorizontalLine (int (c.getBottom() - 62.0f), c.getX() + 24.0f, c.getRight() - 24.0f);
    g.setColour (kDim);
    g.setFont (juce::Font (juce::FontOptions (11.0f)));
    g.drawFittedText ("Korg and M1 are trademarks of Korg Inc. ZA0 is an independent personal project, not affiliated with, "
                      "endorsed by or sponsored by Korg Inc. VST is a registered trademark of Steinberg Media Technologies GmbH.",
                      juce::Rectangle<float> (c.getX() + 32.0f, c.getBottom() - 54.0f, c.getWidth() - 64.0f - 112.0f, 40.0f).toNearestInt(),
                      juce::Justification::centredLeft, 3, 1.0f);
}

void AboutBox::mouseDown (const juce::MouseEvent& e)
{
    if (! card().contains (e.position)) close();
}

bool AboutBox::keyPressed (const juce::KeyPress& key)
{
    if (key == juce::KeyPress::escapeKey || key == juce::KeyPress::returnKey) { close(); return true; }
    return false;
}

void AboutBox::close()
{
    if (onClose) juce::MessageManager::callAsync ([cb = onClose] { cb(); });
}

} // namespace za0::ui
