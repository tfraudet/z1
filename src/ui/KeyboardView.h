// SPDX-License-Identifier: MIT
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

namespace za0::ui {

/// Compact on-screen keyboard (3 octaves + C), shiftable by octaves within the
/// 61-key range of the instrument (MIDI 36-96).
///  - velocity: depends on where the key is hit (front = loud, back = soft);
///  - aftertouch: pen/Force Touch pressure, or dragging down on a held key;
///  - dragging sideways plays a glissando.
class KeyboardView final : public juce::Component
{
public:
    static constexpr int kKeys = 37;
    static constexpr int kLowest = 36, kHighest = 96;

    std::function<void (int note, int velocity)> onNote;   // velocity 0 = note off
    std::function<void (float amount)> onAftertouch;       // 0-1

    void setLowestNote (int note);
    int getLowestNote() const noexcept { return lowest_; }

    /// Height of the bottom band of the component that lies outside the key bed: only the white
    /// keys reach into it, overhanging the front edge of the case (left transparent between them).
    /// The white keys stop kShadowRoom pixels above the bottom, where they cast their shadow.
    void setFrontOverhang (float pixels) { overhang_ = pixels; repaint(); }
    static constexpr float kShadowRoom = 4.0f;

    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;

private:
    struct Key { int note; juce::Rectangle<float> bounds; bool black; };
    std::vector<Key> layout() const;
    int noteAt (juce::Point<float>, float* depth = nullptr) const;
    void press (int note, float depth);
    void release();
    void setAftertouch (float a);

    int lowest_ = 48;
    int down_ = -1;
    float aftertouch_ = 0.0f;
    float pressY_ = 0.0f;
    float overhang_ = 0.0f;
};

} // namespace za0::ui
