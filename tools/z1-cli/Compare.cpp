// SPDX-License-Identifier: MIT
#include "Compare.h"

#include <algorithm>
#include <cmath>
#include <complex>
#include <cstdint>
#include <cstring>
#include <fstream>

namespace z1::compare {

namespace {
std::uint32_t le32 (const std::uint8_t* p) { return std::uint32_t (p[0] | (p[1] << 8) | (p[2] << 16) | (std::uint32_t (p[3]) << 24)); }
std::uint16_t le16 (const std::uint8_t* p) { return std::uint16_t (p[0] | (p[1] << 8)); }

double median (std::vector<double> v)
{
    if (v.empty()) return 0.0;
    std::nth_element (v.begin(), v.begin() + std::ptrdiff_t (v.size() / 2), v.end());
    return v[v.size() / 2];
}

/// In-place radix-2 FFT (size a power of two).
void fft (std::vector<std::complex<double>>& a)
{
    const size_t n = a.size();
    for (size_t i = 1, j = 0; i < n; ++i)
    {
        size_t bit = n >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) std::swap (a[i], a[j]);
    }
    for (size_t len = 2; len <= n; len <<= 1)
    {
        const double ang = -2.0 * M_PI / double (len);
        const std::complex<double> wl (std::cos (ang), std::sin (ang));
        for (size_t i = 0; i < n; i += len)
        {
            std::complex<double> w (1.0);
            for (size_t k = 0; k < len / 2; ++k, w *= wl)
            {
                const auto u = a[i + k], v = a[i + k + len / 2] * w;
                a[i + k] = u + v;
                a[i + k + len / 2] = u - v;
            }
        }
    }
}

/// YIN fundamental estimate of one frame; returns 0 when no clear period is found.
double yin (const float* x, int n, int rate, double minHz, double maxHz)
{
    const int tauMin = std::max (2, int (rate / maxHz)), tauMax = std::min (n / 2, int (rate / minHz));
    std::vector<double> d (size_t (tauMax + 1), 0.0);
    for (int tau = 1; tau <= tauMax; ++tau)
    {
        double s = 0.0;
        for (int i = 0; i < n / 2; ++i) { const double e = x[i] - x[i + tau]; s += e * e; }
        d[size_t (tau)] = s;
    }
    // Cumulative mean normalised difference, first dip under the threshold.
    double running = 0.0;
    std::vector<double> cmnd (d.size(), 1.0);
    for (int tau = 1; tau <= tauMax; ++tau)
    {
        running += d[size_t (tau)];
        cmnd[size_t (tau)] = running > 0 ? d[size_t (tau)] * tau / running : 1.0;
    }
    for (int tau = tauMin; tau < tauMax; ++tau)
        if (cmnd[size_t (tau)] < 0.12)
        {
            while (tau + 1 < tauMax && cmnd[size_t (tau + 1)] < cmnd[size_t (tau)]) ++tau;
            // Parabolic interpolation of the minimum.
            const double a = cmnd[size_t (tau - 1)], b = cmnd[size_t (tau)], c = cmnd[size_t (tau + 1)];
            const double den = a - 2 * b + c;
            const double t = tau + (std::abs (den) > 1e-12 ? 0.5 * (a - c) / den : 0.0);
            return rate / t;
        }
    return 0.0;
}
} // namespace

bool readWav (const std::string& path, std::vector<float>& mono, int& rate, std::string& error)
{
    std::ifstream f (path, std::ios::binary);
    std::vector<std::uint8_t> b ((std::istreambuf_iterator<char> (f)), std::istreambuf_iterator<char>());
    if (b.size() < 12 || std::memcmp (b.data(), "RIFF", 4) != 0 || std::memcmp (b.data() + 8, "WAVE", 4) != 0)
    { error = path + ": not a WAV file"; return false; }

    int format = 0, channels = 0, bits = 0;
    const std::uint8_t* data = nullptr;
    size_t dataSize = 0;
    for (size_t p = 12; p + 8 <= b.size();)
    {
        const std::uint32_t size = le32 (&b[p + 4]);
        const size_t body = p + 8;
        if (body + size > b.size()) break;
        if (std::memcmp (&b[p], "fmt ", 4) == 0 && size >= 16)
        {
            format = le16 (&b[body]);
            channels = le16 (&b[body + 2]);
            rate = int (le32 (&b[body + 4]));
            bits = le16 (&b[body + 14]);
            if (format == 0xFFFE && size >= 26) format = le16 (&b[body + 24]);    // extensible
        }
        else if (std::memcmp (&b[p], "data", 4) == 0) { data = &b[body]; dataSize = size; }
        p = body + size + (size & 1);
    }
    if (data == nullptr || channels <= 0 || ! ((format == 1 && (bits == 16 || bits == 24 || bits == 32)) || (format == 3 && bits == 32)))
    { error = path + ": unsupported WAV format (PCM 16/24/32 or float 32 expected)"; return false; }

    const size_t bytes = size_t (bits / 8), frames = dataSize / (bytes * size_t (channels));
    mono.assign (frames, 0.0f);
    for (size_t i = 0; i < frames; ++i)
    {
        double sum = 0.0;
        for (int c = 0; c < channels; ++c)
        {
            const std::uint8_t* s = data + (i * size_t (channels) + size_t (c)) * bytes;
            double v;
            if (format == 3) { float fl; std::memcpy (&fl, s, 4); v = fl; }
            else if (bits == 16) v = std::int16_t (le16 (s)) / 32768.0;
            else if (bits == 24) v = double (std::int32_t (std::uint32_t (s[0] << 8 | s[1] << 16 | std::uint32_t (s[2]) << 24)) >> 8) / 8388608.0;
            else v = std::int32_t (le32 (s)) / 2147483648.0;
            sum += v;
        }
        mono[i] = float (sum / channels);
    }
    return true;
}

double Analysis::bandCentre (int b) { return 1000.0 * std::pow (2.0, (b - 12) / 3.0); }   // 63 Hz .. 12.7 kHz

Analysis analyse (const std::vector<float>& x, int rate)
{
    Analysis a;
    constexpr int kFrame = 4096;
    const int hop = kFrame / 2;
    if (int (x.size()) < kFrame) return a;

    // Frame energies: the active part is within 40 dB of the loudest frame (skips silence and
    // the fade of the tail, which a lossy encoder handles poorly).
    std::vector<double> energy;
    for (size_t p = 0; p + kFrame <= x.size(); p += size_t (hop))
    {
        double s = 0.0;
        for (int i = 0; i < kFrame; ++i) s += double (x[p + size_t (i)]) * x[p + size_t (i)];
        energy.push_back (s / kFrame);
    }
    const double peak = *std::max_element (energy.begin(), energy.end());
    const double gate = peak * 1e-4;

    std::vector<double> power (kFrame / 2 + 1, 0.0), window (kFrame);
    for (int i = 0; i < kFrame; ++i) window[size_t (i)] = 0.5 - 0.5 * std::cos (2.0 * M_PI * i / kFrame);
    std::vector<std::complex<double>> buf (kFrame);
    std::vector<double> notes, cents;
    double activeEnergy = 0.0;
    int active = 0, voiced = 0;
    for (size_t f = 0; f < energy.size(); ++f)
    {
        if (energy[f] < gate) continue;
        ++active;
        activeEnergy += energy[f];
        const float* frame = x.data() + f * size_t (hop);
        for (int i = 0; i < kFrame; ++i) buf[size_t (i)] = frame[i] * window[size_t (i)];
        fft (buf);
        for (int k = 0; k <= kFrame / 2; ++k) power[size_t (k)] += std::norm (buf[size_t (k)]);

        if (const double hz = yin (frame, 2048, rate, 40.0, 2000.0); hz > 0.0)
        {
            ++voiced;
            const double note = 69.0 + 12.0 * std::log2 (hz / 440.0);
            notes.push_back (note);
            cents.push_back (100.0 * (note - std::round (note)));
        }
    }
    if (active == 0) return a;

    a.rmsDb = 10.0 * std::log10 (std::max (activeEnergy / active, 1e-20));
    a.voicedRatio = double (voiced) / active;
    a.medianNote = median (notes);
    a.tuningCents = median (cents);

    // 1/3-octave bands from the summed power spectrum.
    double total = 0.0, weighted = 0.0, sum = 0.0;
    std::array<double, Analysis::kBands> band {};
    for (int k = 1; k <= kFrame / 2; ++k)
    {
        const double hz = double (k) * rate / kFrame;
        const double p = power[size_t (k)];
        if (hz < 20.0 || hz > 16000.0) continue;
        weighted += hz * p;
        sum += p;
        const int b = int (std::floor (12.0 + 3.0 * std::log2 (hz / 1000.0) + 0.5));
        if (b >= 0 && b < Analysis::kBands) { band[size_t (b)] += p; total += p; }
    }
    a.centroidHz = sum > 0 ? weighted / sum : 0.0;
    for (int b = 0; b < Analysis::kBands; ++b)
        a.bands[size_t (b)] = 10.0 * std::log10 (std::max (band[size_t (b)] / std::max (total, 1e-30), 1e-12));

    // Tilt: least-squares slope of the band levels against octaves.
    double sx = 0, sy = 0, sxx = 0, sxy = 0;
    for (int b = 0; b < Analysis::kBands; ++b)
    {
        const double o = (b - 12) / 3.0, y = a.bands[size_t (b)];
        sx += o; sy += y; sxx += o * o; sxy += o * y;
    }
    const double n = Analysis::kBands;
    a.tiltDbPerOctave = (n * sxy - sx * sy) / (n * sxx - sx * sx);
    return a;
}

Comparison compare (const Analysis& ref, const Analysis& z1)
{
    Comparison c;
    // Spectral envelopes: the bands smoothed over one octave (the harmonics of a few notes make
    // 1/3-octave levels spiky), from one octave under the register of the recording (below it
    // there is only the lowest notes' fundamentals, which depend on the phrase).
    const auto smooth = [] (const Analysis& x)
    {
        std::array<double, Analysis::kBands> e {};
        for (int b = 0; b < Analysis::kBands; ++b)
        {
            double p = 0.0;
            for (int k = std::max (0, b - 1); k <= std::min (Analysis::kBands - 1, b + 1); ++k)
                p += std::pow (10.0, x.bands[size_t (k)] / 10.0);
            e[size_t (b)] = 10.0 * std::log10 (std::max (p, 1e-30));
        }
        return e;
    };
    const auto er = smooth (ref), ez = smooth (z1);
    const double f0 = ref.pitched() ? 440.0 * std::pow (2.0, (ref.medianNote - 69.0) / 12.0) : 0.0;
    double s = 0.0, offset = 0.0;
    int n = 0;
    std::vector<int> used;
    for (int b = 0; b < Analysis::kBands; ++b)
        if (Analysis::bandCentre (b) >= 0.5 * f0 && (er[size_t (b)] > -50.0 || ez[size_t (b)] > -50.0))
        {
            used.push_back (b);
            offset += ez[size_t (b)] - er[size_t (b)];
        }
    if (! used.empty()) offset /= double (used.size());        // same total over the bands compared
    c.envelope.fill (std::nan (""));
    for (const int b : used)
    {
        const double d = ez[size_t (b)] - er[size_t (b)] - offset;
        c.envelope[size_t (b)] = d;
        s += d * d;
        ++n;
    }
    c.spectralDistanceDb = n > 0 ? std::sqrt (s / n) : 0.0;
    c.tiltDifference = z1.tiltDbPerOctave - ref.tiltDbPerOctave;
    c.centroidOctaves = (ref.centroidHz > 0 && z1.centroidHz > 0) ? std::log2 (z1.centroidHz / ref.centroidHz) : 0.0;
    if (ref.pitched() && z1.pitched()) c.tuningDifferenceCents = z1.tuningCents - ref.tuningCents;
    return c;
}

} // namespace z1::compare
