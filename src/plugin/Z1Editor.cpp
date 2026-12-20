// SPDX-License-Identifier: MIT
#include "plugin/Z1Editor.h"

#include "machine/Panel.h"

namespace {
const juce::Colour kPanel (0xff1c1c1e);
const juce::Colour kLcdBack (0xff9fbf2a);
const juce::Colour kLcdInk (0xff1f2a06);

struct ButtonDef { const char* label; const char* name; int led; int x, y; };

// Layout in grid units (provisional; phase 4 replaces it with the skeuomorphic panel).
const ButtonDef kButtons[] = {
    { "INT", "int", z1::machine::LedInt, 0, 0 },           { "CARD", "card", -1, 1, 0 },
    { "COMBI", "combi", z1::machine::LedCombi, 0, 1 },     { "EDIT COMBI", "edit-combi", z1::machine::LedEditCombi, 1, 1 },
    { "PROG", "prog", z1::machine::LedProg, 0, 2 },        { "EDIT PROG", "edit-prog", z1::machine::LedEditProg, 1, 2 },
    { "SEQ", "seq", z1::machine::LedSeq, 0, 3 },           { "GLOBAL", "global", z1::machine::LedGlobal, 1, 3 },
    { "UP", "up", -1, 2, 1 },                              { "DOWN", "down", -1, 2, 2 },
    { "A", "a", -1, 3, 3 }, { "B", "b", -1, 4, 3 }, { "C", "c", -1, 5, 3 }, { "D", "d", -1, 6, 3 },
    { "E", "e", -1, 7, 3 }, { "F", "f", -1, 8, 3 }, { "G", "g", -1, 9, 3 }, { "H", "h", -1, 10, 3 },
    { "PAGE -", "page-", -1, 11, 0 }, { "PAGE +", "page+", -1, 12, 0 },
    { "7", "7", -1, 11, 1 }, { "8", "8", -1, 12, 1 }, { "9", "9", -1, 13, 1 },
    { "4", "4", -1, 11, 2 }, { "5", "5", -1, 12, 2 }, { "6", "6", -1, 13, 2 },
    { "1", "1", -1, 11, 3 }, { "2", "2", -1, 12, 3 }, { "3", "3", -1, 13, 3 },
    { "0", "0", -1, 14, 3 },
    { "BANK HOLD", "bank-hold", z1::machine::LedBankHold, 14, 0 }, { "COMPARE", "compare", z1::machine::LedCompare, 14, 1 },
    { "REC", "rec", z1::machine::LedRec, 15, 1 },           { "START/STOP", "start-stop", -1, 15, 2 },
};
constexpr int kGridX = 16, kGridY = 4;
} // namespace

// ===========================================================================
void Z1LcdComponent::paint (juce::Graphics& g)
{
    auto b = getLocalBounds().toFloat();
    g.setColour (juce::Colours::black);
    g.fillRoundedRectangle (b, 4.0f);
    b = b.reduced (8.0f);
    g.setColour (kLcdBack);
    g.fillRect (b);
    if (! state_.displayOn) return;

    const float cw = b.getWidth() / 40.0f, ch = b.getHeight() / 2.0f;
    const float px = cw / 6.0f, py = ch / 9.0f;     // 5x8 dot matrix with spacing
    g.setColour (kLcdInk);
    // Monospaced glyphs are ~0.6 em wide: size the font so that one glyph fits a cell.
    const float fontHeight = juce::jmin (ch * 0.8f, cw / 0.62f);
    g.setFont (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), fontHeight, juce::Font::plain));

    for (int r = 0; r < 2; ++r)
        for (int c = 0; c < 40; ++c)
        {
            const auto code = state_.chars[size_t (r * 40 + c)];
            const juce::Rectangle<float> cell (b.getX() + float (c) * cw, b.getY() + float (r) * ch, cw, ch);
            if (code < 8)
            {
                for (int y = 0; y < 8; ++y)
                    for (int x = 0; x < 5; ++x)
                        if ((state_.cgram[size_t (code * 8 + y)] >> (4 - x)) & 1)
                            g.fillRect (cell.getX() + float (x) * px, cell.getY() + float (y) * py, px * 0.9f, py * 0.9f);
            }
            else if (code > 0x20 && code < 0x7F)
                g.drawSingleLineText (juce::String::charToString (juce::juce_wchar (code)),
                                      juce::roundToInt (cell.getCentreX()), juce::roundToInt (cell.getCentreY() + fontHeight * 0.35f),
                                      juce::Justification::horizontallyCentred);
        }
}

void Z1PanelButton::paintButton (juce::Graphics& g, bool highlighted, bool down)
{
    auto b = getLocalBounds().toFloat().reduced (2.0f);
    g.setColour (down ? juce::Colour (0xff505055) : (highlighted ? juce::Colour (0xff3e3e44) : juce::Colour (0xff2f2f33)));
    g.fillRoundedRectangle (b, 3.0f);
    g.setColour (juce::Colour (0xff111113));
    g.drawRoundedRectangle (b, 3.0f, 1.0f);

    if (led_ >= 0)
    {
        auto ledArea = b.removeFromTop (10.0f).withSizeKeepingCentre (8.0f, 5.0f).translated (0.0f, 3.0f);
        g.setColour (ledOn_ ? juce::Colour (0xffff3020) : juce::Colour (0xff401410));
        g.fillRoundedRectangle (ledArea, 1.5f);
    }
    g.setColour (juce::Colour (0xffd0d0d0));
    g.setFont (11.0f);
    g.drawFittedText (getButtonText(), b.toNearestInt(), juce::Justification::centred, 2);
}

// ===========================================================================
Z1Editor::Z1Editor (Z1Processor& p)
    : AudioProcessorEditor (p), processor_ (p)
{
    addAndMakeVisible (lcd_);

    for (const auto& def : kButtons)
    {
        auto b = std::make_unique<Z1PanelButton> (def.label, z1::machine::switchCode (def.name), def.led);
        b->onPress = [this] (int code, bool down) { processor_.panelSwitch (code, down); };
        addAndMakeVisible (*b);
        buttons_.push_back (std::move (b));
    }

    keyboard_.setAvailableRange (36, 96);
    keyboard_.setLowestVisibleKey (36);
    keyboard_.setWantsKeyboardFocus (false);
    keyboardState_.addListener (this);
    addAndMakeVisible (keyboard_);

    addAndMakeVisible (chooseRomButton_);
    chooseRomButton_.onClick = [this]
    {
        chooser_ = std::make_unique<juce::FileChooser> ("Select the ROM folder", processor_.getRomDirectory());
        chooser_->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories,
                               [this] (const juce::FileChooser& fc)
                               {
                                   if (auto dir = fc.getResult(); dir.isDirectory())
                                   {
                                       processor_.setRomDirectory (dir);
                                       repaint();
                                   }
                               });
    };

    addAndMakeVisible (factoryResetButton_);
    factoryResetButton_.onClick = [this]
    {
        chooser_ = std::make_unique<juce::FileChooser> ("Select the factory data (ALL DATA SysEx, e.g. M1preld.syx)",
                                                        processor_.getRomDirectory(), "*.syx");
        chooser_->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                               [this] (const juce::FileChooser& fc)
                               {
                                   const auto file = fc.getResult();
                                   if (! file.existsAsFile()) return;
                                   status_ = "Factory reset in progress...";
                                   factoryResetButton_.setEnabled (false);
                                   repaint();
                                   juce::Component::SafePointer<Z1Editor> safe (this);
                                   processor_.factoryReset (file, [safe] (juce::String error)
                                   {
                                       if (! safe) return;
                                       safe->status_ = error.isEmpty() ? "Factory data loaded" : "Factory reset failed: " + error;
                                       safe->factoryResetButton_.setEnabled (true);
                                       safe->repaint();
                                   });
                               });
    };

    setSize (1100, 430);
    startTimerHz (30);
}

Z1Editor::~Z1Editor()
{
    keyboardState_.removeListener (this);
}

void Z1Editor::handleNoteOn (juce::MidiKeyboardState*, int, int note, float velocity)
{
    processor_.panelKey (note, juce::jlimit (1, 127, juce::roundToInt (velocity * 127.0f)));
}

void Z1Editor::handleNoteOff (juce::MidiKeyboardState*, int, int note, float)
{
    processor_.panelKey (note, 0);
}

void Z1Editor::timerCallback()
{
    Z1DisplayState s;
    if (! processor_.readDisplay (s, displaySequence_)) return;
    lcd_.setState (s);
    for (auto& b : buttons_)
        if (b->led() >= 0) b->setLed ((s.leds >> b->led()) & 1);
}

void Z1Editor::paint (juce::Graphics& g)
{
    g.fillAll (kPanel);
    g.setColour (juce::Colour (0xffd8d8d8));
    g.setFont (juce::FontOptions (56.0f, juce::Font::plain));
    g.drawText ("Z1", juce::Rectangle<int> (getWidth() - 150, 10, 140, 70), juce::Justification::centred);
    g.setFont (13.0f);
    g.drawText ("Music Workstation", juce::Rectangle<int> (getWidth() - 150, 74, 140, 18), juce::Justification::centred);

    g.setColour (juce::Colours::lightgrey);
    g.setFont (13.0f);
    auto statusArea = getLocalBounds().removeFromBottom (30).reduced (12, 0);
    g.drawText (status_.isNotEmpty() ? status_ : processor_.getRomStatus(), statusArea.withTrimmedRight (300),
                juce::Justification::centredLeft);
}

void Z1Editor::resized()
{
    auto area = getLocalBounds().reduced (12);
    area.removeFromBottom (24);

    keyboard_.setBounds (area.removeFromBottom (110));
    keyboard_.setKeyWidth (float (keyboard_.getWidth()) / 36.0f);    // 61 keys = 36 white keys
    area.removeFromBottom (10);

    auto top = area.removeFromTop (100);
    top.removeFromRight (150);
    lcd_.setBounds (top.withSizeKeepingCentre (juce::jmin (top.getWidth(), 640), 90));

    area.removeFromTop (12);
    const int cellW = area.getWidth() / kGridX, cellH = area.getHeight() / kGridY;
    for (size_t i = 0; i < buttons_.size(); ++i)
    {
        const auto& def = kButtons[i];
        buttons_[i]->setBounds (area.getX() + def.x * cellW, area.getY() + def.y * cellH, cellW, cellH);
    }

    chooseRomButton_.setBounds (getWidth() - 290, getHeight() - 30, 130, 24);
    factoryResetButton_.setBounds (getWidth() - 150, getHeight() - 30, 138, 24);
}
