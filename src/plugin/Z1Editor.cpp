// SPDX-License-Identifier: MIT
#include "plugin/Z1Editor.h"

#include "plugin/Z1Processor.h"

Z1Editor::Z1Editor (Z1Processor& p)
    : AudioProcessorEditor (p), processor_ (p)
{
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

    setSize (1024, 360);
}

void Z1Editor::paint (juce::Graphics& g)
{
    g.fillAll (juce::Colour (0xff1c1c1e));

    // Z1 logo
    g.setColour (juce::Colour (0xffd8d8d8));
    g.setFont (juce::FontOptions (72.0f, juce::Font::plain));
    g.drawText ("Z1", getLocalBounds().removeFromRight (220).removeFromTop (140), juce::Justification::centred);

    // LCD placeholder
    auto lcd = juce::Rectangle<int> (0, 0, 420, 64).withCentre ({ getWidth() / 2, 110 });
    g.setColour (juce::Colour (0xff0b0b0b));
    g.fillRect (lcd.expanded (14));
    g.setColour (juce::Colour (0xff8fae2a));
    g.fillRect (lcd);
    g.setColour (juce::Colour (0xff2a3a08));
    g.setFont (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), 18.0f, juce::Font::plain));
    g.drawText ("       Music Workstation  Z1", lcd.removeFromTop (32), juce::Justification::centredLeft);
    g.drawText (processor_.isFirmwareLoaded() ? "  Firmware loaded" : "  No firmware", lcd, juce::Justification::centredLeft);

    g.setColour (juce::Colours::lightgrey);
    g.setFont (14.0f);
    g.drawText (processor_.getRomStatus(), getLocalBounds().removeFromBottom (40).reduced (12, 0),
                juce::Justification::centredLeft);
}

void Z1Editor::resized()
{
    chooseRomButton_.setBounds (getWidth() - 140, getHeight() - 36, 128, 26);
}
