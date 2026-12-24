// SPDX-License-Identifier: MIT
//
// Polyphase resampler from the sound chip rate (31.25 kHz) to the host rate, for several
// channels in lockstep (outputs 1-4). Kaiser-windowed sinc, 64 taps at the input rate when
// upsampling (the kernel is stretched when the host rate is lower), 512 phases with linear
// interpolation between them. The coefficients are computed once per output sample and shared
// by all channels.
//
// Passband flat to about 12 kHz (where the emulated output filter already rolls off at
// 24 dB/oct), stopband from about 14.5 kHz at -80 dB.
#pragma once

#include <array>
#include <cstddef>
#include <vector>

namespace za0::sound {

class Resampler
{
public:
    static constexpr int kChannels = 4;

    /// `ratio` = input samples per output sample. `maxOutput` = largest `n` passed to process().
    void prepare (double ratio, int maxOutput);
    void reset();

    /// Writes `n` output samples per channel (a null output pointer skips that channel's
    /// output but keeps it in step) and returns the number of input samples consumed. `in`
    /// must hold at least ceil(n * ratio) + 2 samples per channel.
    int process (const float* const* in, float* const* out, int n);

    /// Delay added by the filter, in input samples.
    int latency() const noexcept { return half_; }

private:
    static constexpr int kPhases = 512;

    double ratio_ = 1.0;
    int half_ = 32, taps_ = 64;
    std::vector<float> table_;                          // (kPhases + 1) rows of taps_ coefficients
    std::array<std::vector<float>, kChannels> work_;    // history (taps_ - 1) + current input
    double pos_ = 0.0;                                  // position of the next output in the input
    std::vector<float> coeffs_;
};

} // namespace za0::sound
