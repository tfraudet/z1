// SPDX-License-Identifier: MIT
#include "Compare.h"

#include <algorithm>
#include <cmath>
#include <complex>
#include <cstdint>
#include <cstring>
#include <fstream>

namespace za0::compare {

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

/// Notes sounding in one frame, by harmonic salience: for each MIDI note, the weighted sum of
/// the spectrum peaks at its first harmonics. The strongest note is taken, its harmonics are
/// removed from the spectrum, and so on, up to three notes (each at least 40 % of the first).
/// Also gives the frequency deviation (cents) of the strongest note, measured on its loudest
/// harmonic with parabolic interpolation (NaN if unclear).
std::vector<int> frameNotes (const std::vector<double>& spectrum, int rate, int size, double& cents)
{
    const double df = double (rate) / size;
    const std::vector<double>& mag = spectrum;
    std::vector<double> rest = spectrum;
    const int bins = int (mag.size());
    const auto peakBin = [&] (const std::vector<double>& m, double hz)
    {
        const int k = int (std::lround (hz / df));
        int best = -1;
        for (int j = std::max (1, k - 1); j <= std::min (bins - 2, k + 1); ++j)
            if (best < 0 || m[size_t (j)] > m[size_t (best)]) best = j;
        return best;
    };
    constexpr int kLow = 36, kHigh = 96;            // the 61-key keyboard
    const auto freq = [] (int n) { return 440.0 * std::pow (2.0, (n - 69) / 12.0); };
    std::vector<std::pair<double, int>> peaks;
    for (int pass = 0; pass < 3; ++pass)
    {
        double best = 0.0;
        int bestNote = -1;
        for (int n = kLow; n <= kHigh; ++n)
        {
            const double f0 = freq (n);
            double s = 0.0, w = 1.0, low = 0.0, loudest = 0.0;
            for (int hh = 1; hh <= 10 && hh * f0 < 0.45 * rate; ++hh, w *= 0.84)
                if (const int k = peakBin (rest, hh * f0); k > 0)
                {
                    const double m = rest[size_t (k)];
                    s += w * m;
                    loudest = std::max (loudest, m);
                    if (hh <= 2) low = std::max (low, m);
                }
            // A note needs its fundamental or octave: otherwise the "note" is only built from
            // the harmonics of higher ones (or noise).
            if (low < 0.25 * loudest) continue;
            if (s > best) { best = s; bestNote = n; }
        }
        if (bestNote < 0 || (! peaks.empty() && best < 0.4 * peaks[0].first)) break;
        peaks.emplace_back (best, bestNote);
        for (int hh = 1; hh <= 10 && hh * freq (bestNote) < 0.45 * rate; ++hh)
        {
            const int k = int (std::lround (hh * freq (bestNote) / df));
            for (int j = std::max (0, k - 2); j <= std::min (bins - 1, k + 2); ++j) rest[size_t (j)] = 0.0;
        }
    }

    cents = std::nan ("");
    std::vector<int> notes;
    for (const auto& p : peaks) notes.push_back (p.second);
    if (! notes.empty() && (peaks.size() == 1 || peaks[1].first < 0.8 * peaks[0].first))
    {
        const int n = notes[0];
        const double f0 = 440.0 * std::pow (2.0, (n - 69) / 12.0);
        int best = -1, bestH = 1;
        for (int hh = 1; hh <= 10 && hh * f0 < 0.45 * rate; ++hh)
            if (const int k = peakBin (mag, hh * f0); k > 1 && hh * f0 > 150.0 && (best < 0 || mag[size_t (k)] > mag[size_t (best)]))
            { best = k; bestH = hh; }
        if (best > 1 && best < bins - 1)
        {
            const double a = std::log (mag[size_t (best - 1)] + 1e-12), b = std::log (mag[size_t (best)] + 1e-12),
                         c = std::log (mag[size_t (best + 1)] + 1e-12);
            const double den = a - 2 * b + c;
            const double k = best + (std::abs (den) > 1e-12 ? 0.5 * (a - c) / den : 0.0);
            const double c0 = 1200.0 * std::log2 (k * df / bestH / f0);
            if (std::abs (c0) < 50.0) cents = c0;
        }
    }
    return notes;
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
    std::vector<double> played, cents, mag (kFrame / 2 + 1);
    std::array<int, 128> histogram {};
    double activeEnergy = 0.0;
    int active = 0;
    for (size_t f = 0; f < energy.size(); ++f)
    {
        if (energy[f] < gate) continue;
        ++active;
        activeEnergy += energy[f];
        const float* frame = x.data() + f * size_t (hop);
        for (int i = 0; i < kFrame; ++i) buf[size_t (i)] = frame[i] * window[size_t (i)];
        fft (buf);
        for (int k = 0; k <= kFrame / 2; ++k) power[size_t (k)] += std::norm (buf[size_t (k)]);

        for (int k = 0; k <= kFrame / 2; ++k) mag[size_t (k)] = std::abs (buf[size_t (k)]);
        double c = 0.0;
        for (const int n : frameNotes (mag, rate, kFrame, c))
        {
            ++histogram[size_t (n)];
            played.push_back (double (n));
        }
        if (! std::isnan (c)) cents.push_back (c);
    }
    if (active == 0) return a;

    a.rmsDb = 10.0 * std::log10 (std::max (activeEnergy / active, 1e-20));
    a.medianNote = median (played);
    a.tuningFrames = int (cents.size());
    a.tuningCents = median (cents);
    std::vector<int> order;
    for (int n = 0; n < 128; ++n) if (histogram[size_t (n)] > 0) order.push_back (n);
    std::stable_sort (order.begin(), order.end(), [&] (int p, int q) { return histogram[size_t (p)] > histogram[size_t (q)]; });
    if (order.size() > 12) order.resize (12);
    // Notes found in few frames (passing notes, detection errors) would weigh as much as the
    // main ones in the probe: keep those played at least a quarter as often as the first.
    if (! order.empty())
    {
        const int most = histogram[size_t (order.front())];
        order.erase (std::remove_if (order.begin(), order.end(), [&] (int n) { return 4 * histogram[size_t (n)] < most; }), order.end());
    }
    std::sort (order.begin(), order.end());
    a.notes = order;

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

Comparison compare (const Analysis& ref, const Analysis& za0)
{
    Comparison c;
    // Spectral envelopes: the bands smoothed over one octave (the harmonics of a few notes make
    // 1/3-octave levels spiky).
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
    const auto er = smooth (ref), ez = smooth (za0);
    // Lowest note found in the recording: below it there are only the fundamentals of notes that
    // the probe may not play in the same proportion.
    const double f0 = ref.notes.empty() ? 0.0 : 440.0 * std::pow (2.0, (ref.notes.front() - 69.0) / 12.0);
    // Distance over the bands where the recording has real energy (within 40 dB of the total):
    // elsewhere the probe may play notes the phrase hardly uses. The envelope is reported for
    // all bands above the lowest note, so that an excess of ZA0 stays visible.
    std::vector<int> shown, used;
    for (int b = 0; b < Analysis::kBands; ++b)
        if (Analysis::bandCentre (b) >= 0.7 * f0 && (er[size_t (b)] > -50.0 || ez[size_t (b)] > -50.0))
        {
            shown.push_back (b);
            if (er[size_t (b)] > -40.0) used.push_back (b);
        }
    double offset = 0.0;
    for (const int b : used) offset += ez[size_t (b)] - er[size_t (b)];
    if (! used.empty()) offset /= double (used.size());        // same total over the bands compared
    c.envelope.fill (std::nan (""));
    for (const int b : shown) c.envelope[size_t (b)] = ez[size_t (b)] - er[size_t (b)] - offset;
    double s = 0.0;
    int n = 0;
    for (const int b : used) { s += c.envelope[size_t (b)] * c.envelope[size_t (b)]; ++n; }
    c.spectralDistanceDb = n > 0 ? std::sqrt (s / n) : 0.0;
    c.tiltDifference = za0.tiltDbPerOctave - ref.tiltDbPerOctave;
    c.centroidOctaves = (ref.centroidHz > 0 && za0.centroidHz > 0) ? std::log2 (za0.centroidHz / ref.centroidHz) : 0.0;
    if (ref.pitched() && za0.pitched()) c.tuningDifferenceCents = za0.tuningCents - ref.tuningCents;
    return c;
}

} // namespace za0::compare
