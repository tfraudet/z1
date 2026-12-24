// SPDX-License-Identifier: MIT
#include "sound/OutputStage.h"

#include <algorithm>
#include <cmath>

namespace za0::sound {

OutputStage::OutputStage (double sampleRate) noexcept
{
    // Bilinear transform with the cutoff prewarped: the response is exact at fc, and the
    // analog slope is squeezed into the band below fs/2 (the images above are removed
    // by the resampler).
    const double k = std::tan (M_PI * kCutoffHz / sampleRate);
    const double q[2] { 0.54119610, 1.30656296 };
    for (int s = 0; s < 2; ++s)
    {
        const double norm = 1.0 / (1.0 + k / q[s] + k * k);
        auto& b = sections_[std::size_t (s)];
        b.b0 = float (k * k * norm);
        b.b1 = 2.0f * b.b0;
        b.b2 = b.b0;
        b.a1 = float (2.0 * (k * k - 1.0) * norm);
        b.a2 = float ((1.0 - k / q[s] + k * k) * norm);
    }
}

void OutputStage::reset() noexcept
{
    for (auto& s : state_) s.fill (0.0f);
}

float OutputStage::quantise (float x) noexcept
{
    const float v = std::clamp (std::nearbyint (x * 32768.0f), -32768.0f, 32767.0f);
    return v * (1.0f / 32768.0f);
}

void OutputStage::process (float* io) noexcept
{
    for (int c = 0; c < kChannels; ++c)
    {
        float x = quantise (io[c]);
        auto& z = state_[std::size_t (c)];
        for (int s = 0; s < 2; ++s)
        {
            // Transposed direct form II.
            const auto& b = sections_[std::size_t (s)];
            const float y = b.b0 * x + z[size_t (2 * s)];
            z[size_t (2 * s)] = b.b1 * x - b.a1 * y + z[size_t (2 * s + 1)];
            z[size_t (2 * s + 1)] = b.b2 * x - b.a2 * y;
            x = y;
        }
        // Flush denormals of the decaying state.
        for (auto& v : z) if (std::abs (v) < 1e-20f) v = 0.0f;
        io[c] = x;
    }
}

} // namespace za0::sound
