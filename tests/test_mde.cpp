// SPDX-License-Identifier: MIT
//
// MB87405 (MDE) instruction model, on small hand-written programs (doc/re/mde.md).
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "sound/Mde.h"

#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

using za0::sound::Mde;

namespace {

/// One instruction. The control fields (op, write, loadT, g) are stored in the next word.
struct Ins
{
    std::uint16_t a = 0;
    int coef = 0;          // -511..511, / 512
    bool r = false;        // coefficient = fraction register (sign of coef)
    bool negR = false;
    int src = 0;           // 0 MR, 1 ACC, 2 T, 3 LFO, 4-7 buses A-D
    int op = 0;            // 0 c*X, 1 X + c*X, 2 ACC + c*X, 3 T + c*X
    bool write = false;
    bool loadT = false;
    int g = 0, h = 0;
    int dac = -1;          // 0-3: this word sends the accumulator before it to DAC slot q
};

constexpr int kSrcA = 4, kSrcB = 5;
constexpr int kOut1 = 3;   // Q value of output 1/L

void load (Mde& m, const std::vector<Ins>& prog)
{
    std::array<std::uint64_t, Mde::kWords> w {};
    for (int k = 0; k < Mde::kWords; ++k)
    {
        const Ins i = k < int (prog.size()) ? prog[size_t (k)] : Ins {};
        const Ins p = k > 0 && k - 1 < int (prog.size()) ? prog[size_t (k - 1)] : Ins {};
        const int slot = ((k + 2) >> 5) & 3;
        const int mag = i.coef < 0 ? -i.coef : i.coef;
        const bool neg = i.r ? i.negR : i.coef < 0;
        const std::uint64_t w1 = std::uint64_t (mag & 0x1FF) | (neg ? 1u << 9 : 0u) | (i.r ? 1u << 10 : 0u)
                               | std::uint64_t (i.src & 7) << 11 | std::uint64_t (p.op & 3) << 14;
        const std::uint64_t w2 = std::uint64_t (i.dac >= 0 ? i.dac : slot) | (p.loadT ? 1u << 3 : 0u)
                               | std::uint64_t (p.g & 15) << 4 | std::uint64_t (i.h & 31) << 8
                               | (p.write ? 1u << 14 : 0u);
        w[size_t (k)] = std::uint64_t (i.a) | w1 << 16 | w2 << 32;
    }
    // Upload through the CPU ports, as the firmware does.
    m.write (0x50E, 0x13);
    for (int k = 0; k < Mde::kWords; ++k)
    {
        for (int b = 0; b < 6; ++b) m.write (std::uint16_t (0x500 + 2 * b), std::uint8_t (w[size_t (k)] >> (8 * b)));
        m.write (0x50C, std::uint8_t (k));
    }
    m.write (0x50E, 0x12);
}

std::vector<float> run (Mde& m, int samples, float a, float b, int impulseAt = -1)
{
    std::vector<float> out1;
    for (int n = 0; n < samples; ++n)
    {
        const float in[4] { impulseAt < 0 || n == impulseAt ? a : 0.0f, b, 0, 0 };
        float out[4];
        m.process (in, out);
        out1.push_back (out[0]);
    }
    return out1;
}

} // namespace

TEST_CASE ("MDE: the program is uploaded through ports 0500-050E", "[mde]")
{
    Mde m;
    load (m, { Ins { 0x1234, -3, false, false, kSrcB, 2 } });
    const auto w0 = m.word (0), w1 = m.word (1);
    CHECK ((w0 & 0xFFFF) == 0x1234);
    CHECK (((w0 >> 16) & 0x3FF) == 0x203);          // magnitude 3, sign bit 9
    CHECK (((w0 >> 27) & 7) == std::uint64_t (kSrcB));
    CHECK (((w1 >> 30) & 3) == 2);                  // its op lives in the next word
}

TEST_CASE ("MDE: offsets are relative to a pointer that moves one word per sample", "[mde]")
{
    Mde m;
    load (m, {
        Ins { 0, 511, false, false, kSrcA, 0 },                  // ACC = A
        Ins { 0, 0, false, false, 0, 2, true },                  // write offset 0 (ACC before)
        Ins { 100, 0, false, false, 0, 2 },                      // read offset 100
        Ins { 0, 511, false, false, 0, 0 },                      // ACC = data read
        Ins { 0, 0, false, false, 0, 2, false, false, 0, 0, kOut1 },
    });
    const auto out = run (m, 200, 0.5f, 0.0f, 10);
    for (int n = 0; n < 200; ++n)
    {
        if (n == 110) CHECK (out[size_t (n)] == Catch::Approx (0.5 * (511.0 / 512) * (511.0 / 512)).margin (1e-6));
        else CHECK (out[size_t (n)] == 0.0f);
    }
}

TEST_CASE ("MDE: ALU operations and the T register", "[mde]")
{
    Mde m;
    load (m, {
        Ins { 0, 256, false, false, kSrcA, 0 },                  // ACC = 0.5 A
        Ins { 0, 256, false, false, 1, 1 },                      // ACC = X + 0.5 X = 0.75 A
        Ins { 0, -128, false, false, kSrcB, 2, false, true },    // ACC -= 0.25 B ; T = ACC
        Ins { 0, 256, false, false, kSrcB, 3 },                  // ACC = T + 0.5 B
        Ins { 0, 0, false, false, 0, 2, false, false, 0, 0, kOut1 },
    });
    const auto out = run (m, 4, 0.4f, 0.2f);
    CHECK (out[3] == Catch::Approx (0.75 * 0.4 - 0.25 * 0.2 + 0.5 * 0.2).margin (1e-6));
}

TEST_CASE ("MDE: LFO speed and table interpolation", "[mde]")
{
    Mde m;
    constexpr std::uint16_t kSpeed = 0x100;                      // 0x100 * 31250 / 2^20 = 7.63 Hz
    load (m, {
        Ins { kSpeed, 0, false, false, 1, 2, false, false, 8, 2 },        // phase += speed, pointer = phase
        Ins { 0, 0, true, true, 3, 1, false, false, 0, 0x0C },            // ACC = (1 - f) T[i]
        Ins { 0x2000, 0, false, false, 1, 2, false, false, 0, 2 },        // pointer = next table entry
        Ins { 0, 0, true, false, 3, 2, false, false, 0, 0x0C },           // ACC += f T[i + 1]
        Ins { 0, 0, false, false, 0, 2, false, false, 0, 0, kOut1 },
    });
    const auto out = run (m, 31250, 0, 0);
    std::vector<int> rising;
    float peak = 0;
    for (size_t n = 1; n < out.size(); ++n)
    {
        peak = std::max (peak, out[n]);
        if (out[n - 1] < 0.5f && out[n] >= 0.5f) rising.push_back (int (n));
    }
    REQUIRE (rising.size() >= 3);
    CHECK (rising[2] - rising[1] == Catch::Approx (4096).margin (2));   // 2^20 / 0x100 samples
    CHECK (peak == Catch::Approx (1.0).margin (0.01));          // unipolar: 0..1
}

TEST_CASE ("MDE: modulated reads interpolate between two delay taps", "[mde]")
{
    Mde m;
    load (m, {
        Ins { 0, 511, false, false, kSrcA, 0 },                           // ACC = A
        Ins { 0, 0, false, false, 0, 2, true },                           // write offset 0
        Ins { 100, 0, false, false, 0, 2, false, false, 4 },              // base read: AR = 100
        Ins { 0, 5, false, false, kSrcB, 0, false, false, 2 },            // MOD = 5/512 -> +2.5 words
        Ins { 0, 0, false, false, 0, 0, false, false, 0, 1 },             // read AR + 0
        Ins { 1, 0, true, true, 0, 1, false, false, 0, 1 },               // read AR + 1; ACC = (1 - f) tap0
        Ins { 0, 0, true, false, 0, 2 },                                  // ACC += f tap1
        Ins { 0, 0, false, false, 0, 2, false, false, 0, 0, kOut1 },
    });
    const auto out = run (m, 200, 0.8f, 1.0f, 10);
    CHECK (out[112] == Catch::Approx (0.8 * (511.0 / 512) * 0.5).margin (1e-4));
    CHECK (out[113] == Catch::Approx (0.8 * (511.0 / 512) * 0.5).margin (1e-4));
    CHECK (out[111] == 0.0f);
    CHECK (out[114] == 0.0f);
}

TEST_CASE ("MDE: control 13h mutes the outputs and clears the delay memory", "[mde]")
{
    Mde m;
    load (m, {
        Ins { 0, 511, false, false, kSrcA, 0 },
        Ins { 0, 0, false, false, 0, 2, true },
        Ins { 50, 0, false, false, 0, 2 },
        Ins { 0, 511, false, false, 0, 0 },
        Ins { 0, 0, false, false, 0, 2, false, false, 0, 0, kOut1 },
    });
    run (m, 20, 0.5f, 0.0f, 10);           // the impulse is in the delay line
    m.write (0x50E, 0x13);
    float out[4];
    const float in[4] { 0.3f, 0, 0, 0 };
    m.process (in, out);
    CHECK (out[0] == 0.0f);
    m.write (0x50E, 0x12);
    const auto after = run (m, 100, 0.0f, 0.0f);
    for (float x : after) CHECK (x == 0.0f);
}

TEST_CASE ("MDE: a slot with an undecoded waveshaper falls back to a saturation curve", "[mde]")
{
    // Word 2 = slot input, a table read without LFO pointer (src 3, H 0) marks the slot as
    // a waveshaper, word 8 reads ACC at 7FFA = wet output (H52).
    std::vector<Ins> prog (10);
    prog[2] = Ins { 0, 511, false, false, kSrcA, 0 };
    prog[3] = Ins { 0, 0, false, false, 3, 0 };
    prog[8] = Ins { 0x7FFA, 511, false, false, 1, 0 };
    prog[9] = Ins { 0, 0, false, false, 0, 2, false, false, 0, 0, kOut1 };
    Mde m;
    load (m, prog);
    for (const float a : { 0.05f, 0.5f, -0.5f, 2.0f })
    {
        const auto out = run (m, 2, a, 0.0f);
        const double expected = 0.25 * std::tanh (4.0 * a * (511.0 / 512)) * (511.0 / 512);
        CHECK (out[1] == Catch::Approx (expected).margin (1e-5));
    }
}
