// SPDX-License-Identifier: MIT
#include <catch2/catch_test_macros.hpp>

#include "sound/Resampler.h"

#include <cmath>
#include <random>
#include <vector>

using za0::sound::Resampler;

namespace {
constexpr double kIn = 31250.0;

/// Streams a sine at `freq` (Hz, input rate kIn) through the resampler in blocks of random
/// size, as the plugin does, and returns the output at `outRate`.
std::vector<float> run (double freq, double outRate, int outputs, double amplitude = 0.5)
{
    const double ratio = kIn / outRate;
    Resampler r;
    r.prepare (ratio, 1024);
    std::vector<float> fifo;
    long long produced = 0;     // input samples generated so far
    std::vector<float> result;
    std::mt19937 rng (7);
    std::vector<float> o0 (1024), o1 (1024), o2 (1024), o3 (1024);
    while (int (result.size()) < outputs)
    {
        const int n = 1 + int (rng() % 1024);
        const int need = int (std::ceil (n * ratio)) + 4;
        while (int (fifo.size()) < need)
            fifo.push_back (float (amplitude * std::sin (2.0 * M_PI * freq * double (produced++) / kIn)));
        const float* in[4] = { fifo.data(), fifo.data(), fifo.data(), fifo.data() };
        float* out[4] = { o0.data(), o1.data(), nullptr, o3.data() };
        const int used = r.process (in, out, n);
        for (int i = 0; i < n; ++i)
        {
            REQUIRE (o0[size_t (i)] == o1[size_t (i)]);        // channels in lockstep
            result.push_back (o0[size_t (i)]);
        }
        fifo.erase (fifo.begin(), fifo.begin() + used);
    }
    return result;
}

/// Amplitude of the component at `freq` (Hz) in `x` sampled at `rate` (single-bin DFT).
double level (const std::vector<float>& x, size_t from, double freq, double rate)
{
    double re = 0.0, im = 0.0, wsum = 0.0;
    const size_t n = x.size() - from;
    for (size_t i = 0; i < n; ++i)
    {
        const double w = 0.5 - 0.5 * std::cos (2.0 * M_PI * double (i) / double (n));    // Hann
        re += w * x[from + i] * std::cos (2.0 * M_PI * freq * double (i) / rate);
        im += w * x[from + i] * std::sin (2.0 * M_PI * freq * double (i) / rate);
        wsum += w;
    }
    return 2.0 * std::sqrt (re * re + im * im) / wsum;
}
} // namespace

TEST_CASE ("Resampler: passband gain and delay at 44.1 kHz", "[resampler]")
{
    const auto y = run (1000.0, 44100.0, 30000);
    CHECK (std::abs (level (y, 2000, 1000.0, 44100.0) - 0.5) < 0.5 * 0.002);     // flat within 0.02 dB

    // Output = input delayed by latency() input samples.
    Resampler r;
    r.prepare (kIn / 44100.0, 1024);
    const double delay = r.latency() / kIn;
    double err = 0.0;
    for (size_t i = 2000; i < y.size(); ++i)
    {
        const double t = double (i) / 44100.0 - delay;
        err = std::max (err, std::abs (y[i] - 0.5 * std::sin (2.0 * M_PI * 1000.0 * t)));
    }
    CHECK (err < 0.5 * 1e-3);       // better than -60 dB of the signal
}

TEST_CASE ("Resampler: 10 kHz is passed, images of the sound chip rate are rejected", "[resampler]")
{
    for (const double rate : { 44100.0, 48000.0, 96000.0 })
    {
        const auto y = run (10000.0, rate, 40000);
        CHECK (std::abs (level (y, 4000, 10000.0, rate) - 0.5) < 0.5 * 0.06);       // within 0.5 dB
        CHECK (level (y, 4000, kIn - 10000.0, rate) < 0.5 * 1e-3);               // image below -60 dB
    }
}

TEST_CASE ("Resampler: below the sound chip rate the kernel follows the output Nyquist", "[resampler]")
{
    // 22.05 kHz host: a 14 kHz input would alias to 8.05 kHz; it must be filtered out.
    const auto y = run (14000.0, 22050.0, 30000);
    CHECK (level (y, 3000, 22050.0 - 14000.0, 22050.0) < 0.5 * 1e-3);
    const auto z = run (5000.0, 22050.0, 30000);
    CHECK (std::abs (level (z, 3000, 5000.0, 22050.0) - 0.5) < 0.5 * 0.06);
}
