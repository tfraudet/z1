// SPDX-License-Identifier: MIT
#include "sound/SoundChips.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace za0::sound {

namespace {

constexpr double kPi = 3.14159265358979323846;

// The two VDF stages in cascade form the 24 dB/oct low-pass of the voice. Neither has a
// resonance control; their Q values make the cascade a 4th-order Butterworth (H42).
constexpr double kQ1 = 0.5412;   // VDF1
constexpr double kQ2 = 1.3066;   // VDF2

// Balance values of the firmware pan table (DS:0854) at A and at B (H35).
constexpr double kPanA = 0x003F / 4096.0;
constexpr double kPanB = 0x0FC0 / 4096.0;

constexpr float kAmpScale = 1.0f / 8192.0f;
constexpr float kPcmScale = 1.0f / 32768.0f;

int clampLevel (int v) noexcept { return std::clamp (v, 0, 0x1FFF); }

} // namespace

// --- ramps -----------------------------------------------------------------------------
void SoundChips::Ramp::step() noexcept
{
    if (current == target || slope == 0) return;
    current += slope;
    // The slope moves towards the target and stops there; a slope of the wrong sign
    // (or a large one such as 1000h) reaches the target at once (H33, H41).
    if (slope > 0 ? current > target : current < target) current = target;
}

// --- setup -------------------------------------------------------------------------------
SoundChips::SoundChips()
{
    buildCoefficients (nullptr);
}

void SoundChips::reset()
{
    voices_ = {};
    time_ = 0;
    lastLink_ = 0;
    vdf_.fill (0);
    tg_.fill (0);
}

void SoundChips::setRoms (const std::int16_t* words, std::size_t count, const std::uint8_t* maskRom)
{
    pcm_ = words;
    pcmWords_ = words != nullptr ? count : 0;
    buildCoefficients (maskRom);
}

void SoundChips::buildCoefficients (const std::uint8_t* maskRom)
{
    // IC20 offsets 8000-8FFF (low bytes) and 9000-9FFF (high bytes): -8192 cos(w) for
    // each 12-bit cutoff index (H42). Index 0 is all zero: the filter is closed.
    for (std::size_t i = 0; i < omega_.size(); ++i)
    {
        double w;
        if (maskRom != nullptr)
        {
            const auto t1 = std::int16_t (std::uint16_t (maskRom[0x8000 + i] | (maskRom[0x9000 + i] << 8)));
            w = std::acos (std::clamp (-double (t1) / 8192.0, -1.0, 1.0));
        }
        else
        {
            w = 0.093775 * std::pow (2.0, double (i) / 895.5);    // fit of the table (0.05 octave)
        }
        w = std::clamp (w, 1.0e-4, 3.05);
        omega_[i] = float (w);

        const auto design = [w] (double q)
        {
            const double alpha = std::sin (w) / (2.0 * q), cw = std::cos (w), a0 = 1.0 + alpha;
            return Coefficients { float ((1.0 - cw) * 0.5 / a0), float (-2.0 * cw / a0), float ((1.0 - alpha) / a0) };
        };
        coef1_[i] = design (kQ1);
        coef2_[i] = design (kQ2);
    }

    // Closed filter: no input, the state decays with the poles of the lowest cutoff.
    coef1_[0] = { 0.0f, coef1_[1].a1, coef1_[1].a2 };
    coef2_[0] = { 0.0f, coef2_[1].a1, coef2_[1].a2 };
    omega_[0] = 0.0f;
}

double SoundChips::cutoffHz (int value) const noexcept
{
    return double (omega_[std::size_t (clampLevel (value) >> 1)]) * kSampleRate / (2.0 * kPi);
}

// --- registers ---------------------------------------------------------------------------
void SoundChips::write (std::uint16_t port, std::uint8_t value)
{
    if (port >= 0x0200 && port < 0x0500)
    {
        vdf_[std::size_t ((port - 0x0200) >> 1)] = value;
        if (port & 2) vdfWrite (std::uint16_t (port - 2));    // the high byte latches the register
    }
    else if (port >= 0x1000 && port < 0x1280)
    {
        if (port >= 0x1200 && port < 0x1220)
        {
            keyOn ((port - 0x1200) >> 1, (value & 1) != 0);
            return;
        }
        const auto i = std::size_t ((port - 0x1000) >> 1);
        tg_[i] = value;
        if ((port & 0x0187) == 0x0006)    // 1006+8v: high byte of the pitch
            setPitch (voices_[std::size_t ((port & 0x7F) >> 3)], tg_[i - 1] | (value << 8));
    }
}

std::uint8_t SoundChips::read (std::uint16_t port) const
{
    if (port >= 0x1200 && port < 0x1220)     // bit 0: sample still playing (H30)
        return voices_[std::size_t ((port - 0x1200) >> 1)].playing ? 1 : 0;
    return 0;                                // 1254 bit 0 (busy) and VDF: never busy
}

void SoundChips::vdfWrite (std::uint16_t lowPort)
{
    const auto index = std::size_t ((lowPort - 0x0200) >> 1);
    const int value = vdf_[index] | (vdf_[index + 1] << 8);
    auto& v = voices_[std::size_t ((lowPort & 0x3F) >> 2)];
    const auto slope = int (std::int16_t (std::uint16_t (value)));

    switch (lowPort & ~0x3F)
    {
        case 0x200: v.amp1.slope = slope; break;
        case 0x240: v.amp1.target = clampLevel (value); break;
        case 0x280: v.cut1.slope = slope; break;
        case 0x2C0: v.cut1.target = clampLevel (value); break;
        case 0x300: setPan (v, value); break;
        case 0x400: v.amp2.slope = slope; break;
        case 0x440: v.amp2.target = clampLevel (value); break;
        case 0x480: v.cut2.slope = slope; break;
        case 0x4C0: v.cut2.target = clampLevel (value); break;
        default: break;
    }
}

void SoundChips::setPan (Voice& v, int value)
{
    std::fill (std::begin (v.gain), std::end (v.gain), 0.0f);
    switch ((value >> 12) & 3)
    {
        case 0:
        {
            // A/B balance. The firmware value is ~sqrt(position): constant-power pan,
            // normalised so that A and B are pure (H35).
            const double p = (value & 0x0FFF) / 4096.0;
            const double pos = std::clamp ((p * p - kPanA * kPanA) / (kPanB * kPanB - kPanA * kPanA), 0.0, 1.0);
            v.gain[0] = float (std::sqrt (1.0 - pos));
            v.gain[1] = float (std::sqrt (pos));
            break;
        }
        case 1: v.gain[2] = 1.0f; break;                               // C
        case 2: v.gain[3] = 1.0f; break;                               // D
        default: v.gain[2] = v.gain[3] = 0.70710678f; break;           // C+D
    }
}

void SoundChips::keyOn (int index, bool on)
{
    auto& v = voices_[std::size_t (index)];
    if (on && ! v.keyLatch)
    {
        const auto le32 = [this] (std::size_t i)
        {
            return std::uint32_t (tg_[i] | (tg_[i + 1] << 8) | (tg_[i + 2] << 16)) | (std::uint32_t (tg_[i + 3]) << 24);
        };
        const auto vi = std::size_t (index) * 4;
        const auto start = le32 (0x40 + vi), loop = le32 (0x80 + vi), end = le32 (0xC0 + vi);

        v.base = ((end >> 20) & 0xF) << 20;     // bank (H44)
        v.end = end & 0xFFFFF;
        v.loop = loop & 0xFFFFF;
        v.loopOn = ((loop >> 24) & 0x04) != 0;  // H34
        v.period = v.end > v.loop ? v.end - v.loop : 1;
        v.start = start;
        v.position = start;                      // 20.12 word address
        v.wrapped = false;
        v.running = v.playing = true;
        v.startedAt = time_;
        linkLayer (v);
    }
    else if (! on)
    {
        v.running = v.playing = false;
        v.link = 0;
    }
    v.keyLatch = on;
}

void SoundChips::linkLayer (Voice& v)
{
    v.link = 0;
    Voice* layer = nullptr;
    for (auto& o : voices_)
    {
        if (&o == &v || ! o.playing || time_ - o.startedAt > std::uint64_t (kLayerWindow)) continue;
        if (o.start != v.start || o.base != v.base || o.loop != v.loop || o.end != v.end || o.loopOn != v.loopOn) continue;
        // Same key: within half a semitone, which keeps the detune of the layers.
        if (std::abs (o.pitch - v.pitch) * 32 > v.pitch) continue;
        if (layer == nullptr || o.startedAt < layer->startedAt) layer = &o;
    }
    if (layer == nullptr) return;

    if (layer->link == 0) layer->link = ++lastLink_;
    v.link = layer->link;
    v.position = layer->position;
    v.wrapped = layer->wrapped;
}

void SoundChips::setPitch (Voice& v, int value)
{
    // Linked voices with the same pitch receive the same sequence of values, one after the
    // other: the first write moves them all. Detuned layers keep their own pitch.
    if (v.link != 0)
        for (auto& o : voices_)
            if (&o != &v && o.link == v.link && o.pitchRegister == v.pitchRegister) o.pitch = value;
    v.pitch = v.pitchRegister = value;
}

// --- address generator ---------------------------------------------------------------------
void SoundChips::advance (Voice& v, std::uint64_t steps) noexcept
{
    if (! v.running) return;
    v.position += std::uint64_t (v.pitch) * steps;
    const auto limit = std::uint64_t (v.end) << 12;
    if (v.position >= limit)
    {
        // The end address is exclusive: word `end` is never played, the word after
        // end - 1 is `loop` (H43). Back by whole loop periods. One-shot samples loop on
        // their last few words (a constant tail) but report the end (H30, H34).
        const auto p = std::uint64_t (v.period) << 12;
        v.position -= ((v.position - limit) / p + 1) * p;
        v.wrapped = true;
        if (! v.loopOn) v.playing = false;
    }
}

float SoundChips::fetch (const Voice& v, std::int64_t word) const noexcept
{
    const auto end = std::int64_t (v.end);
    const auto period = std::int64_t (v.period);
    if (word >= end) word -= period * ((word - end) / period + 1);
    else if (v.wrapped && word < std::int64_t (v.loop)) word += period;    // history before the loop point is its end
    if (word < 0) word = 0;
    const auto a = std::size_t (v.base) + std::size_t (word & 0xFFFFF);
    return a < pcmWords_ ? float (pcm_[a]) * kPcmScale : 0.0f;
}

float SoundChips::sampleAt (const Voice& v) const noexcept
{
    // 4-point Hermite interpolation. The chip's own interpolator (IC20 low half, H40)
    // is not decoded yet.
    const auto i = std::int64_t (v.position >> 12);
    const float t = float (v.position & 0xFFF) * (1.0f / 4096.0f);
    const float xm1 = fetch (v, i - 1), x0 = fetch (v, i), x1 = fetch (v, i + 1), x2 = fetch (v, i + 2);
    const float c1 = 0.5f * (x1 - xm1);
    const float c2 = xm1 - 2.5f * x0 + 2.0f * x1 - 0.5f * x2;
    const float c3 = 0.5f * (x2 - xm1) + 1.5f * (x0 - x1);
    return ((c3 * t + c2) * t + c1) * t + x0;
}

// --- rendering -------------------------------------------------------------------------------
void SoundChips::render (int n, float* const* buses)
{
    for (int b = 0; b < kBuses; ++b)
        std::fill (buses[b], buses[b] + n, 0.0f);
    time_ += std::uint64_t (n);

    for (auto& v : voices_)
    {
        if (v.amp2.current == 0 && v.amp2.target == 0)
        {
            // Silent voice: only the address generator and the ramps move.
            for (int i = 0; i < n; ++i) { v.amp1.step(); v.cut1.step(); v.cut2.step(); }
            advance (v, std::uint64_t (n));
            v.filter1.clear();
            v.filter2.clear();
            continue;
        }

        const bool sound = v.running && pcm_ != nullptr;
        for (int i = 0; i < n; ++i)
        {
            v.amp1.step(); v.cut1.step(); v.amp2.step(); v.cut2.step();

            float x = 0.0f;
            if (sound) x = sampleAt (v);
            advance (v, 1);

            x = v.filter1.process (x, coef1_[std::size_t (v.cut1.current >> 1)]) * (float (v.amp1.current) * kAmpScale);
            x = v.filter2.process (x, coef2_[std::size_t (v.cut2.current >> 1)]) * (float (v.amp2.current) * kAmpScale * kBusGain);

            for (int b = 0; b < kBuses; ++b)
                buses[b][i] += x * v.gain[b];
        }
    }
}

} // namespace za0::sound
