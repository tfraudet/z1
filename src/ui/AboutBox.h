// SPDX-License-Identifier: MIT
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>

namespace za0::ui {

/// "About ZA0" box: a card drawn over the panel (in panel coordinates, so it scales with the
/// window), on a dimmed backdrop. Closed by OK, Escape or a click outside the card.
class AboutBox final : public juce::Component
{
public:
    struct Info
    {
        juce::String version;      // e.g. "0.1.0"
        juce::String format;       // plug-in format: "VST3", "AU", "Standalone"...
        juce::String firmware;     // ROM status line, e.g. "Firmware rev 19 OK"
        juce::String romFolder;    // full path of the ROM folder
    };

    explicit AboutBox (const Info& info);

    std::function<void()> onClose;

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent&) override;
    bool keyPressed (const juce::KeyPress&) override;

    static constexpr int kCardWidth = 640, kCardHeight = 340;

private:
    juce::Rectangle<float> card() const;
    void close();

    Info info_;
    juce::HyperlinkButton link_;
    juce::TextButton ok_ { "OK" };
};

} // namespace za0::ui
