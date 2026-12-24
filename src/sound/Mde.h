// SPDX-License-Identifier: MIT
//
// Model of the MB87405 "MDE" effects processor, run at the instruction level from the
// 128-word program that the real firmware uploads (doc/re/mde.md, hypotheses H45-H52).
//
// One program pass per sample (31.25 kHz). Word layout, 48 bits:
//
//   bits  0-15  A    delay RAM offset, relative to a pointer that moves one word per sample
//   bits 16-24  C    coefficient magnitude, C / 512
//   bit  25     S    coefficient sign (1 = negative)
//   bit  26     R    the coefficient comes from the fraction register instead of C
//   bits 27-29  src  operand: 0 memory data read by the previous instruction, 1 accumulator,
//                    2 T register, 3 LFO table, 4-7 input buses A, B, C, D
//   bits 30-31  op   ALU operation of the PREVIOUS instruction
//   bits 32-33  Q    output slot: differs from ((k + 2) >> 5) & 3 on a DAC output word
//   bit  35     F8   T <- accumulator, for the previous instruction
//   bits 36-39  G    side effects of the previous instruction (fraction / modulation / LFO)
//   bits 40-44  H    LFO pointer, modulated read, sign latch
//   bit  45     tri  triangle LFO table instead of sine
//   bit  46     P    the previous instruction writes the memory instead of reading it
//
// So an instruction k takes its address, operand and coefficient from word k, and its
// operation, write flag, T load and side effects from word k + 1.
#pragma once

#include <array>
#include <cstdint>
#include <vector>

namespace za0::sound {

class Mde
{
public:
    static constexpr int kWords = 128;
    static constexpr int kOutputs = 4;   ///< 0 = out 1/L, 1 = out 2/R, 2 = out 3, 3 = out 4

    Mde();

    /// Power-on reset: program, registers and delay memory cleared.
    void reset();

    /// CPU port write (0500-050E, even addresses).
    void write (std::uint16_t port, std::uint8_t value);

    /// Runs one program pass: in[0..3] = buses A-D, out[0..3] = outputs 1/L, 2/R, 3, 4.
    void process (const float* in, float* out) noexcept;

    /// Raw 48-bit program word (tests, tools).
    std::uint64_t word (int k) const noexcept { return raw_[std::size_t (k & 127)]; }
    /// Writes a program word directly (tests).
    void setWord (int k, std::uint64_t w) noexcept;

private:
    struct Instr
    {
        std::uint16_t a = 0;      // offset
        float c = 0;              // signed coefficient (C, S)
        bool sign = false;        // S (applied to the fraction register when R)
        bool r = false;
        std::uint8_t src = 0;
        std::uint8_t q = 0;       // output slot of this word
        bool output = false;      // the pre-instruction accumulator goes to DAC q
        std::uint8_t h = 0;
        bool tri = false;
        // fields of the next word, applying to this instruction
        std::uint8_t op = 0;
        bool write = false, loadT = false;
        std::uint8_t g = 0;
    };

    void decode (int k) noexcept;
    void analyse() noexcept;

    // Over Drive and Distortion (H52): their waveshaping words (sign latch, LFO-less table
    // reads) are not decoded. In a slot that contains them, the words between the input
    // sum (word 2) and the dry/wet balance are replaced by a saturation curve whose drive
    // and level come from the program's own coefficients (words 3 and 1D).
    struct Shaper
    {
        bool active = false;
        int inputWord = 0, wetWord = 0, wetWord2 = -1;   // wetWord2: right channel of a mono shaper
        float drive = 1, level = 0.5f, out = 0;
    };
    std::array<Shaper, 2> shapers_ {};    // slot 0 = effect 2 (words 0-56), 1 = effect 1 (57-113)
    bool dirty_ = true;
    float shaperInput_ = 0;

    std::array<std::uint64_t, kWords> raw_ {};
    std::array<Instr, kWords> prog_ {};
    std::array<std::uint8_t, 6> latch_ {};
    std::uint8_t control_ = 0;

    std::vector<float> mem_;              // 64 K words of delay RAM
    std::uint16_t ptr_ = 0;
    float acc_ = 0, t_ = 0, mr_ = 0;
    float frac_ = 0;                      // fraction register (R coefficients)
    float sign_ = 1;                      // latched sign (H bit 2)
    std::uint16_t ar_ = 0;                // base address of the modulated reads
    std::uint32_t lfoPtr_ = 0;            // LFO table pointer, 20 bits
    std::array<std::uint32_t, 4> phase_ {}; // LFO phases: [slot * 2 + lfo]
};

} // namespace za0::sound
