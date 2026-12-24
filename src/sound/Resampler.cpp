// SPDX-License-Identifier: MIT
#include "sound/Resampler.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace za0::sound {

namespace {
constexpr double kCutoff = 0.42;     // of the input rate (13.1 kHz at 31.25 kHz)
constexpr double kBeta = 8.0;        // Kaiser window: about -80 dB sidelobes
constexpr int kHalfTaps = 32;        // at the input rate, when upsampling

double besselI0 (double x)
{
    double sum = 1.0, term = 1.0;
    for (int k = 1; k < 50; ++k)
    {
        term *= (x / (2.0 * k)) * (x / (2.0 * k));
        sum += term;
        if (term < 1e-12 * sum) break;
    }
    return sum;
}
} // namespace

void Resampler::prepare (double ratio, int maxOutput)
{
    ratio_ = ratio;
    // Below the sound chip rate the kernel follows the output Nyquist frequency.
    const double scale = std::min (1.0, 1.0 / ratio);
    half_ = int (std::ceil (kHalfTaps / scale));
    taps_ = 2 * half_;
    const double fc = kCutoff * scale;
    const double i0Beta = besselI0 (kBeta);

    // Row q, tap k: h (q / kPhases - half + k), normalised to unit DC gain.
    table_.assign (size_t (kPhases + 1) * size_t (taps_), 0.0f);
    for (int q = 0; q <= kPhases; ++q)
    {
        const double phase = double (q) / kPhases;
        double sum = 0.0;
        std::vector<double> row (static_cast<size_t> (taps_));
        for (int k = 0; k < taps_; ++k)
        {
            const double x = phase - half_ + k;
            const double u = 2.0 * fc * x;
            const double sinc = std::abs (u) < 1e-12 ? 1.0 : std::sin (M_PI * u) / (M_PI * u);
            const double w = x / half_;
            const double window = std::abs (w) >= 1.0 ? 0.0 : besselI0 (kBeta * std::sqrt (1.0 - w * w)) / i0Beta;
            row[size_t (k)] = sinc * window;
            sum += row[size_t (k)];
        }
        for (int k = 0; k < taps_; ++k)
            table_[size_t (q * taps_ + k)] = float (row[size_t (k)] / sum);
    }

    coeffs_.assign (size_t (taps_), 0.0f);
    const auto capacity = size_t (taps_) + size_t (std::ceil ((maxOutput + 2) * ratio)) + 4;
    for (auto& w : work_) w.assign (capacity, 0.0f);
    reset();
}

void Resampler::reset()
{
    for (auto& w : work_) std::fill (w.begin(), w.end(), 0.0f);
    pos_ = 0.0;
}

int Resampler::process (const float* const* in, float* const* out, int n)
{
    if (n <= 0) return 0;
    const int history = taps_ - 1;

    // Input samples needed: the newest one used by the last output, and those consumed.
    const double end = pos_ + n * ratio_;
    const int consumed = int (std::floor (end));
    const int needed = std::max (int (std::floor (pos_ + (n - 1) * ratio_)) + 1, consumed);
    for (int ch = 0; ch < kChannels; ++ch)
        std::memcpy (work_[size_t (ch)].data() + history, in[ch], size_t (needed) * sizeof (float));

    double p = pos_;
    for (int j = 0; j < n; ++j, p += ratio_)
    {
        // Newest input sample i = floor (p) sits at work index history + i.
        const int i = int (p);
        const double frac = (p - i) * kPhases;
        const int q = std::min (int (frac), kPhases - 1);
        const float f = float (frac - q);
        const float* r0 = table_.data() + size_t (q * taps_);
        const float* r1 = r0 + taps_;
        for (int k = 0; k < taps_; ++k) coeffs_[size_t (k)] = r0[k] + f * (r1[k] - r0[k]);

        // Tap k multiplies x[i - (taps - 1) + k], i.e. the window ending at the newest sample;
        // the kernel rows are laid out from the oldest to the newest sample.
        const int start = i;      // work index of x[i - (taps - 1)]
        for (int ch = 0; ch < kChannels; ++ch)
        {
            if (out[ch] == nullptr) continue;
            const float* x = work_[size_t (ch)].data() + start;
            float acc = 0.0f;
            for (int k = 0; k < taps_; ++k) acc += x[k] * coeffs_[size_t (taps_ - 1 - k)];
            out[ch][j] = acc;
        }
    }

    // Keep the history before the next unconsumed sample.
    for (auto& w : work_)
        std::memmove (w.data(), w.data() + consumed, size_t (history) * sizeof (float));
    pos_ = end - consumed;
    return consumed;
}

} // namespace za0::sound
