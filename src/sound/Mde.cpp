// SPDX-License-Identifier: MIT
#include "sound/Mde.h"

#include <algorithm>
#include <cmath>

namespace za0::sound {

namespace {

// Execution starts at word 126; the delay pointer moves just before it.
constexpr std::array<int, Mde::kWords> makeOrder()
{
    std::array<int, Mde::kWords> o {};
    o[0] = 126;
    o[1] = 127;
    for (int k = 0; k < 126; ++k) o[std::size_t (k + 2)] = k;
    return o;
}
constexpr auto kOrder = makeOrder();

// LFO tables: 8 points per cycle, interpolated linearly by the program itself (H49).
constexpr float kSine[8] { 0.0f, 0.70710678f, 1.0f, 0.70710678f, 0.0f, -0.70710678f, -1.0f, -0.70710678f };
constexpr float kTriangle[8] { 0.0f, 0.5f, 1.0f, 0.5f, 0.0f, -0.5f, -1.0f, -0.5f };

// Modulated reads: the modulation register (an accumulator value) times this many words (H50).
constexpr float kModScale = 256.0f;

constexpr float kAccLimit = 4.0f;   // accumulator headroom (H51)
constexpr float kMemLimit = 1.0f;   // delay RAM and DAC full scale

constexpr std::uint32_t kPhaseMask = 0xFFFFF;

} // namespace

Mde::Mde() : mem_ (0x10000, 0.0f) { reset(); }

void Mde::reset()
{
    raw_.fill (0);
    for (int k = 0; k < kWords; ++k) decode (k);
    latch_.fill (0);
    control_ = 0;
    std::fill (mem_.begin(), mem_.end(), 0.0f);
    ptr_ = 0;
    acc_ = t_ = mr_ = frac_ = 0;
    sign_ = 1;
    ar_ = 0;
    lfoPtr_ = 0;
    phase_.fill (0);
    shaperInput_ = 0;
    dirty_ = true;
}

void Mde::setWord (int k, std::uint64_t w) noexcept
{
    k &= 127;
    raw_[std::size_t (k)] = w & 0xFFFFFFFFFFFFull;
    decode (k);
    decode ((k + 127) & 127);   // its control fields belong to the previous instruction
    dirty_ = true;
}

void Mde::analyse() noexcept
{
    dirty_ = false;
    for (int slot = 0; slot < 2; ++slot)
    {
        const int base = slot == 0 ? 0 : 57;
        auto& sh = shapers_[std::size_t (slot)];
        sh = {};
        bool nonLinear = false;
        for (int k = base; k < base + 57; ++k)
        {
            const auto& i = prog_[std::size_t (k)];
            nonLinear = nonLinear || (i.src == 3 && (i.h & 0x1C) == 0);
        }
        if (! nonLinear) continue;
        for (int k = base + 8; k < base + 57 && sh.wetWord == 0; ++k)
        {
            const auto& i = prog_[std::size_t (k)];
            if ((i.a & 0x7FFF) == 0x7FFA && i.src == 1) sh.wetWord = k;
        }
        if (sh.wetWord == 0) continue;
        for (int k = sh.wetWord + 1; k < base + 57; ++k)
        {
            const auto& i = prog_[std::size_t (k)];
            if ((i.a & 0x7FFF) == 0x7FFB && i.src == 1) { sh.wetWord2 = k; break; }
        }
        sh.active = true;
        sh.inputWord = base + 2;
        const float drive = std::max (0.0f, prog_[std::size_t (base + 3)].c);
        sh.drive = std::pow (1.0f + drive, 4.0f) * 4.0f;
        const float level = std::fabs (prog_[std::size_t (base + 0x1D)].c);
        sh.level = level > 0 ? level : 0.25f;
    }
}

void Mde::write (std::uint16_t port, std::uint8_t value)
{
    const int reg = (port >> 1) & 7;
    if (reg < 6)
    {
        latch_[std::size_t (reg)] = value;
    }
    else if (reg == 6)
    {
        std::uint64_t w = 0;
        for (int i = 5; i >= 0; --i) w = (w << 8) | latch_[std::size_t (i)];
        setWord (value & 127, w);
    }
    else
    {
        // 13h before a program upload, 12h after (H37). The delay memory is cleared at the
        // start of an upload so that the new program does not run on the old one's data
        // (the firmware mutes the outputs meanwhile anyway).
        if ((value & 1) != 0 && (control_ & 1) == 0)
        {
            std::fill (mem_.begin(), mem_.end(), 0.0f);
            acc_ = t_ = mr_ = 0;
        }
        control_ = value;
    }
}

void Mde::decode (int k) noexcept
{
    const auto w = raw_[std::size_t (k)];
    const auto n = raw_[std::size_t ((k + 1) & 127)];
    const auto w1 = std::uint32_t ((w >> 16) & 0xFFFF);
    const auto w2 = std::uint32_t ((w >> 32) & 0xFFFF);
    const auto n1 = std::uint32_t ((n >> 16) & 0xFFFF);
    const auto n2 = std::uint32_t ((n >> 32) & 0xFFFF);

    auto& i = prog_[std::size_t (k)];
    i.a = std::uint16_t (w & 0xFFFF);
    i.sign = ((w1 >> 9) & 1) != 0;
    i.c = float (w1 & 0x1FF) / 512.0f * (i.sign ? -1.0f : 1.0f);
    i.r = ((w1 >> 10) & 1) != 0;
    i.src = std::uint8_t ((w1 >> 11) & 7);
    i.q = std::uint8_t (w2 & 3);
    i.output = i.q != (((k + 2) >> 5) & 3);
    i.h = std::uint8_t ((w2 >> 8) & 31);
    i.tri = ((w2 >> 13) & 1) != 0;
    i.op = std::uint8_t ((n1 >> 14) & 3);
    i.write = ((n2 >> 14) & 1) != 0;
    i.loadT = ((n2 >> 3) & 1) != 0;
    i.g = std::uint8_t ((n2 >> 4) & 15);
}

void Mde::process (const float* in, float* out) noexcept
{
    // Q 3 = out 1/L, 2 = out 2/R, 1 = out 3, 0 = out 4.
    float dac[4] { 0, 0, 0, 0 };

    if ((control_ & 1) != 0)
    {
        for (int o = 0; o < kOutputs; ++o) out[o] = 0;
        return;
    }

    if (dirty_) analyse();

    --ptr_;
    for (const int k : kOrder)
    {
        const auto& i = prog_[std::size_t (k)];
        auto& sh = shapers_[k >= 57 && k < 114 ? 1 : 0];
        if (sh.active && k > sh.inputWord && k <= sh.wetWord)
        {
            if (k < sh.wetWord) continue;
            sh.out = sh.level * std::tanh (sh.drive * shaperInput_);
            acc_ = t_ = sh.out;        // the skipped words leave their result in ACC and T
        }
        if (sh.active && k == sh.wetWord2) acc_ = sh.out;
        if (i.output) dac[i.q] = acc_;

        float x;
        switch (i.src)
        {
            case 0: x = mr_; break;
            case 1: x = acc_; break;
            case 2: x = t_; break;
            case 3:
            {
                // LFO table at the pointer, unipolar: the programs add depth * LFO to a base
                // delay that may be as short as the write offset (flanger at 0 ms), so the
                // value must stay >= 0 (H48). H bit 3 clear inverts it (180-degree channel).
                // H bit 4 reads a second, convex shape (squared): the flanger wave shape
                // subtracts a share of it from the first one (H49).
                float b = (i.tri ? kTriangle : kSine)[(lfoPtr_ >> 17) & 7];
                if ((i.h & 0x1C) != 0 && (i.h & 0x08) == 0) b = -b;
                x = 0.5f + 0.5f * b;
                if ((i.h & 0x10) != 0) x *= x;
                break;
            }
            default: x = in[i.src - 4]; break;
        }
        if (i.src != 3)
        {
            if ((i.h & 4) != 0) sign_ = x < 0 ? -1.0f : 1.0f;
            if ((i.h & 8) != 0) x *= sign_;
        }

        const float c = i.r ? (i.sign ? -frac_ : frac_) : i.c;
        const std::uint16_t eff = (i.h & 3) == 1 ? std::uint16_t (ar_ + i.a) : i.a;
        float& cell = mem_[std::uint16_t (ptr_ + eff)];

        const float pre = acc_;
        float a;
        switch (i.op)
        {
            case 0:  a = c * x; break;
            case 1:  a = x + c * x; break;
            case 2:  a = pre + c * x; break;
            default: a = t_ + c * x; break;
        }
        acc_ = std::clamp (a, -kAccLimit, kAccLimit);

        if (i.write) cell = std::clamp (pre, -kMemLimit, kMemLimit);
        else mr_ = cell;

        if (i.loadT) t_ = acc_;
        if (sh.active && k == sh.inputWord) shaperInput_ = acc_;

        if (i.g != 0)
        {
            if ((i.g & 1) != 0) frac_ = std::clamp (acc_, -1.0f, 1.0f);
            if ((i.g & 4) != 0) ar_ = eff;
            if ((i.g & 2) != 0)
            {
                const float m = acc_ * kModScale;
                const float fl = std::floor (m);
                ar_ = std::uint16_t (ar_ + int (fl));
                frac_ = m - fl;
            }
        }
        if ((i.h & 2) != 0)
        {
            // LFO pointer word. With G bit 3 it is the phase update: phase += A (20 bits,
            // f = A * 31250 / 2^20 Hz); otherwise the pointer is the phase plus A table steps.
            auto& ph = phase_[std::size_t ((k >= 57 && k < 114 ? 2 : 0) + (i.h & 1))];
            if ((i.g & 8) != 0)
            {
                ph = (ph + i.a) & kPhaseMask;
                lfoPtr_ = ph;
            }
            else
            {
                lfoPtr_ = (ph + (std::uint32_t (i.a) << 4)) & kPhaseMask;
            }
            frac_ = float (lfoPtr_ & 0x1FFFF) / 131072.0f;
        }
    }

    out[0] = std::clamp (dac[3], -kMemLimit, kMemLimit);
    out[1] = std::clamp (dac[2], -kMemLimit, kMemLimit);
    out[2] = std::clamp (dac[1], -kMemLimit, kMemLimit);
    out[3] = std::clamp (dac[0], -kMemLimit, kMemLimit);
}

} // namespace za0::sound
