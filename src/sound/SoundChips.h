// SPDX-License-Identifier: MIT
//
// Functional model of the sound chips of the main board, driven by the register writes
// of the real firmware (semantics in doc/re/tg-registers.md, hypotheses H30-H44):
//
//   TG   (ports 1000-127F): 16 PCM address generators. Linear phase increment (4.12),
//        start / loop / end addresses, loop flag, bank, key-on, "still playing" status.
//   VDF1 (ports 0200-02FF) and VDF2 (0400-04FF): per voice, a low-pass filter followed
//        by an amplifier. Each parameter is a (target, slope) pair: the chip ramps from
//        the current value to the target by `slope` every sample.
//   Pan  (ports 0300-033F): A/B balance or C, C+D, D bus assignment.
//
// Layered voices: the firmware starts the voices of a note one after the other, about 1.25 ms
// apart, and updates their pitch with the same delay. Two layers of the same sample would
// then cancel each other's harmonics (a comb filter that an LFO sweeps, heard as a detune).
// The model deliberately departs from the register timing here: such voices are linked,
// i.e. they play in phase and change pitch together.
//
// The engine runs at 31.25 kHz (32 MHz / 1024, H39), i.e. 256 CPU clocks per sample.
// Its output is the four buses A, B, C, D; the effects (MDE) come in phase 7.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace za0::sound {

class SoundChips
{
public:
    static constexpr int kSampleRate = 31250;
    static constexpr int kClocksPerSample = 256;
    static constexpr int kVoices = 16;
    static constexpr int kBuses = 4;    ///< A, B, C, D
    /// Voices that start the same sample within this time (5 ms) are layers of one note.
    static constexpr int kLayerWindow = kSampleRate / 200;

    SoundChips();

    /// Power-on reset: registers and voices cleared.
    void reset();

    /// PCM words (2 M words: two banks of 1 M) and the 64 KiB DSP mask ROM (IC20 = IC26 = IC30).
    /// Without PCM the address generators still run, so the status bits stay correct.
    /// Without the mask ROM the cutoff curve falls back to an exponential fit (H42).
    void setRoms (const std::int16_t* words, std::size_t count, const std::uint8_t* maskRom);

    void write (std::uint16_t port, std::uint8_t value);
    std::uint8_t read (std::uint16_t port) const;

    /// Renders `n` samples into buses[0..3] (A, B, C, D), overwriting them.
    void render (int n, float* const* buses);

    // --- inspection (tests, tools) ---
    bool voicePlaying (int v) const noexcept { return voices_[std::size_t (v & 15)].playing; }
    bool voiceRunning (int v) const noexcept { return voices_[std::size_t (v & 15)].running; }
    int voicePitch (int v) const noexcept { return voices_[std::size_t (v & 15)].pitch; }
    /// Current word address (within the bank), with its fraction.
    double voicePosition (int v) const noexcept { return double (voices_[std::size_t (v & 15)].position) / 4096.0; }
    /// Current (ramped) VDF2 amplitude and cutoff, 0-1FFF.
    int voiceAmplitude (int v) const noexcept { return voices_[std::size_t (v & 15)].amp2.current; }
    int voiceCutoff (int v) const noexcept { return voices_[std::size_t (v & 15)].cut2.current; }
    /// Gain of voice `v` to bus `b` (0-3 = A-D) set by its pan register.
    float voiceBusGain (int v, int b) const noexcept { return voices_[std::size_t (v & 15)].gain[b & 3]; }
    /// Cutoff frequency (Hz) of a cutoff register value (0-1FFF), 0 = closed.
    double cutoffHz (int value) const noexcept;

    /// Gain from a full-scale sample at unity amplitude to a bus.
    static constexpr float kBusGain = 0.5f;

    /// Stereo mix used until the effects (phase 7) and the separate outputs (phase 8)
    /// exist: A left, B right, C and D in the centre.
    static void mixStereo (const float* const* buses, float* left, float* right, int n) noexcept
    {
        for (int i = 0; i < n; ++i)
        {
            const float centre = 0.70710678f * (buses[2][i] + buses[3][i]);
            left[i] = buses[0][i] + centre;
            right[i] = buses[1][i] + centre;
        }
    }

private:
    struct Ramp
    {
        int current = 0, target = 0, slope = 0;
        void step() noexcept;
    };

    struct Coefficients { float b0 = 0, a1 = 0, a2 = 0; };    // low-pass biquad: b = b0 * (1, 2, 1)

    struct Biquad
    {
        float s1 = 0, s2 = 0;
        float process (float x, const Coefficients& c) noexcept
        {
            const float bx = c.b0 * x;
            const float y = bx + s1;
            s1 = 2.0f * bx - c.a1 * y + s2;
            s2 = bx - c.a2 * y;
            return y;
        }
        void clear() noexcept { s1 = s2 = 0; }
    };

    struct Voice
    {
        // TG
        std::uint64_t position = 0;     // word address within the bank << 12
        std::uint32_t loop = 0, end = 0, period = 1;
        std::uint32_t base = 0;         // bank * 1 M words
        int pitch = 0;                  // 0x1000 = original speed
        int pitchRegister = 0;          // last value written; `pitch` may already follow a linked voice
        std::uint32_t start = 0;        // start address latched at key-on (20.12)
        std::uint64_t startedAt = 0;    // time of the key-on, in samples
        std::uint32_t link = 0;         // voices with the same non-zero link play in phase
        bool loopOn = false;
        bool wrapped = false;           // the loop has been entered from its end at least once
        bool running = false;           // generator started by key-on, stopped by key-on = 0
        bool playing = false;           // status bit: cleared at the end of a one-shot sample
        bool keyLatch = false;
        // VDF
        Ramp amp1, cut1, amp2, cut2;
        Biquad filter1, filter2;
        float gain[kBuses] {};
    };

    void keyOn (int v, bool on);
    void linkLayer (Voice& voice);
    void setPitch (Voice& voice, int value);
    void vdfWrite (std::uint16_t lowPort);
    void setPan (Voice& voice, int value);
    float sampleAt (const Voice& voice) const noexcept;
    float fetch (const Voice& voice, std::int64_t word) const noexcept;
    static void advance (Voice& voice, std::uint64_t steps) noexcept;
    void buildCoefficients (const std::uint8_t* maskRom);

    std::array<Voice, kVoices> voices_ {};
    std::uint64_t time_ = 0;                     // samples rendered since the reset
    std::uint32_t lastLink_ = 0;
    std::array<std::uint8_t, 0x180> vdf_ {};     // byte at port 0200 + 2i
    std::array<std::uint8_t, 0x140> tg_ {};      // byte at port 1000 + 2i
    std::array<Coefficients, 4096> coef1_ {}, coef2_ {};
    std::array<float, 4096> omega_ {};           // digital cutoff (rad/sample) per table index
    const std::int16_t* pcm_ = nullptr;
    std::size_t pcmWords_ = 0;
};

} // namespace za0::sound
