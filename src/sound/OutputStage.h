// SPDX-License-Identifier: MIT
//
// Analog output stage of the four outputs: 16-bit DAC (PCM54) and 24 dB/oct
// reconstruction low-pass filter (H53).
#pragma once

#include <array>

namespace za0::sound {

class OutputStage
{
public:
    static constexpr int kChannels = 4;
    static constexpr double kCutoffHz = 12000.0;    // H53

    explicit OutputStage (double sampleRate = 31250.0) noexcept;

    void reset() noexcept;
    /// One sample of the four outputs, in place. Input full scale = ±1.
    void process (float* io) noexcept;

    /// 16-bit two's complement DAC, ±1 full scale.
    static float quantise (float x) noexcept;

private:
    struct Biquad
    {
        float b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0;
    };
    std::array<Biquad, 2> sections_ {};    // Butterworth, 4th order: Q 0.541 and 1.307
    std::array<std::array<float, 4>, kChannels> state_ {};   // z1, z2 of each section
};

} // namespace za0::sound
