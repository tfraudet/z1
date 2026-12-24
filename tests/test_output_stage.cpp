// SPDX-License-Identifier: MIT
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "sound/OutputStage.h"

#include <cmath>
#include <vector>

using za0::sound::OutputStage;

namespace {

/// Steady-state gain (dB) of output `channel` for a sine at `hz`.
double gainDb (double hz, int channel = 0)
{
    OutputStage s;
    constexpr double fs = 31250.0;
    double in2 = 0, out2 = 0;
    for (int n = 0; n < 40000; ++n)
    {
        const float x = float (0.5 * std::sin (2 * M_PI * hz * n / fs));
        float io[4] {};
        io[channel] = x;
        s.process (io);
        if (n >= 8000) { in2 += double (x) * x; out2 += double (io[channel]) * io[channel]; }
    }
    return 10.0 * std::log10 (out2 / in2);
}

} // namespace

TEST_CASE ("Output stage: 16-bit DAC", "[output]")
{
    CHECK (OutputStage::quantise (0.0f) == 0.0f);
    CHECK (OutputStage::quantise (1.0f / 32768.0f * 0.4f) == 0.0f);
    CHECK (OutputStage::quantise (1.0f / 32768.0f * 0.6f) == 1.0f / 32768.0f);
    CHECK (OutputStage::quantise (2.0f) == 32767.0f / 32768.0f);
    CHECK (OutputStage::quantise (-2.0f) == -1.0f);
}

TEST_CASE ("Output stage: 24 dB/oct low-pass at 12 kHz", "[output]")
{
    CHECK (gainDb (100.0) == Catch::Approx (0.0).margin (0.05));
    CHECK (gainDb (1000.0, 3) == Catch::Approx (0.0).margin (0.05));
    CHECK (gainDb (OutputStage::kCutoffHz) == Catch::Approx (-3.0).margin (0.1));
    CHECK (gainDb (14000.0) < -10.0);
    // Butterworth: flat pass band, no peak.
    for (double hz = 200; hz < 10000; hz *= 1.5) CHECK (gainDb (hz) < 0.05);
}

TEST_CASE ("Output stage: channels are independent and silence stays silent", "[output]")
{
    OutputStage s;
    for (int n = 0; n < 1000; ++n)
    {
        float io[4] { n == 0 ? 1.0f : 0.0f, 0, 0, 0 };
        s.process (io);
        CHECK (io[1] == 0.0f);
        CHECK (io[2] == 0.0f);
        CHECK (io[3] == 0.0f);
    }
    float io[4] {};
    s.process (io);
    CHECK (io[0] == 0.0f);    // the impulse response has died out (denormals flushed)
}
