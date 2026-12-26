// SPDX-License-Identifier: MIT
//
// Sound chip model (TG, VDF, pan) driven through its registers, as the firmware does.
// The last test renders the real firmware with the PCM ROMs (skipped without them).
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "machine/M1Machine.h"
#include "rom/PcmRom.h"
#include "rom/RomSet.h"
#include "sound/SoundChips.h"

#include <array>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <memory>
#include <vector>

using namespace za0;
using za0::sound::SoundChips;

namespace {

constexpr double kPi = 3.14159265358979323846;

/// VDF and pan registers: low byte at p, high byte at p + 2, one voice every 4 ports.
void vdf16 (SoundChips& s, int bank, int voice, int value)
{
    const auto p = std::uint16_t (bank + 4 * voice);
    s.write (p, std::uint8_t (value));
    s.write (std::uint16_t (p + 2), std::uint8_t (value >> 8));
}

/// TG registers: 32-bit values over 4 ports (step 2), one voice every 8 ports.
void tg32 (SoundChips& s, int bank, int voice, std::uint32_t value)
{
    for (int k = 0; k < 4; ++k)
        s.write (std::uint16_t (bank + 8 * voice + 2 * k), std::uint8_t (value >> (8 * k)));
}

void setPitch (SoundChips& s, int voice, int inc)
{
    s.write (std::uint16_t (0x1004 + 8 * voice), std::uint8_t (inc));
    s.write (std::uint16_t (0x1006 + 8 * voice), std::uint8_t (inc >> 8));
}

/// Loads a sample like the firmware: start << 12, loop | flags << 24, end | bank << 20.
void setSample (SoundChips& s, int voice, std::uint32_t start, std::uint32_t loop, std::uint32_t end, bool looped, int bank = 0)
{
    tg32 (s, 0x1080, voice, start << 12);
    tg32 (s, 0x1100, voice, loop | (looped ? 0x04000000u : 0u));
    tg32 (s, 0x1180, voice, end | (std::uint32_t (bank) << 20));
}

void keyOn (SoundChips& s, int voice, bool on) { s.write (std::uint16_t (0x1200 + 2 * voice), on ? 1 : 0); }

/// Open filters and full amplitude, reached at once (slope 1000h).
void openVoice (SoundChips& s, int voice, int amp = 0x1FFF)
{
    for (int bank : { 0x200, 0x280, 0x400, 0x480 }) vdf16 (s, bank, voice, 0x1000);
    vdf16 (s, 0x240, voice, 0x1FFF);
    vdf16 (s, 0x2C0, voice, 0x1FD2);
    vdf16 (s, 0x440, voice, amp);
    vdf16 (s, 0x4C0, voice, 0x1FFF);
}

struct Render
{
    std::array<std::vector<float>, 4> bus;
    explicit Render (SoundChips& s, int n)
    {
        for (auto& b : bus) b.assign (size_t (n), 0.0f);
        float* out[4] { bus[0].data(), bus[1].data(), bus[2].data(), bus[3].data() };
        s.render (n, out);
    }
    double rms (int b) const
    {
        double sum = 0;
        for (float x : bus[size_t (b)]) sum += double (x) * x;
        return std::sqrt (sum / double (bus[size_t (b)].size()));
    }
};

/// Frequency of the strongest component, by a DFT scan with parabolic refinement.
double dominantFrequency (const std::vector<float>& x, double fs, double lo, double hi)
{
    auto power = [&] (double f)
    {
        double re = 0, im = 0;
        for (size_t i = 0; i < x.size(); ++i)
        {
            const double w = 0.5 - 0.5 * std::cos (2 * kPi * double (i) / double (x.size()));
            re += w * x[i] * std::cos (2 * kPi * f * double (i) / fs);
            im -= w * x[i] * std::sin (2 * kPi * f * double (i) / fs);
        }
        return re * re + im * im;
    };
    const double step = 0.25;
    double best = lo, bestPower = -1;
    for (double f = lo; f <= hi; f += step)
        if (const double p = power (f); p > bestPower) { bestPower = p; best = f; }
    const double a = power (best - step), b = bestPower, c = power (best + step);
    const double den = a - 2 * b + c;
    return den != 0.0 ? best + 0.5 * step * (a - c) / den : best;
}

} // namespace

TEST_CASE ("TG: the end address is exclusive and the loop repeats end - loop words", "[sound]")
{
    SoundChips s;
    setPitch (s, 0, 0x1000);
    setSample (s, 0, 100, 104, 112, true);
    keyOn (s, 0, true);
    CHECK (s.voicePosition (0) == Catch::Approx (100));

    Render (s, 11);
    CHECK (s.voicePosition (0) == Catch::Approx (111));    // last word before the end
    Render (s, 1);
    CHECK (s.voicePosition (0) == Catch::Approx (104));    // back to the loop point
    Render (s, 8 * 1000 + 3);
    CHECK (s.voicePosition (0) == Catch::Approx (107));
    CHECK (s.voicePlaying (0));
    CHECK (s.read (0x1200) == 1);
}

TEST_CASE ("TG: one-shot samples report their end, key-on 0 stops the voice", "[sound]")
{
    SoundChips s;
    setPitch (s, 3, 0x2000);                                // twice the original speed
    setSample (s, 3, 0x40000, 0x400FB, 0x40100, false);     // 5-word tail, flag 04 clear
    keyOn (s, 3, true);
    Render (s, 0x7F);                                       // 256 words at twice the speed: 128 samples
    CHECK (s.voicePlaying (3));
    CHECK (s.read (0x1206) == 1);
    Render (s, 1);
    CHECK_FALSE (s.voicePlaying (3));                       // status bit: sample finished (H30)
    CHECK (s.read (0x1206) == 0);
    CHECK (s.voiceRunning (3));                             // the generator still loops on the tail
    CHECK (s.voicePosition (3) >= 0x400FB);

    keyOn (s, 3, false);
    CHECK_FALSE (s.voiceRunning (3));
    keyOn (s, 3, true);                                     // rising edge: restart at the start address
    CHECK (s.voicePlaying (3));
    CHECK (s.voicePosition (3) == Catch::Approx (0x40000));
}

TEST_CASE ("TG: the pitch register is a 4.12 phase increment, banks select the second megaword", "[sound]")
{
    // One 64-word sine cycle in bank 1, garbage at the same address in bank 0.
    std::vector<std::int16_t> pcm (PcmRom::kWords, 0);
    for (int i = 0; i < 64; ++i)
    {
        pcm[size_t (0x100000 + 0x2000 + i)] = std::int16_t (std::lround (20000 * std::sin (2 * kPi * i / 64)));
        pcm[size_t (0x2000 + i)] = std::int16_t (i & 1 ? 30000 : -30000);
    }
    SoundChips s;
    s.setRoms (pcm.data(), pcm.size(), nullptr);
    openVoice (s, 0);
    vdf16 (s, 0x300, 0, 0x003F);                            // pan A
    setPitch (s, 0, 0x1800);
    setSample (s, 0, 0x2000, 0x2000, 0x2040, true, 1);
    keyOn (s, 0, true);

    Render warm (s, 512);
    Render r (s, 8192);
    const double expected = SoundChips::kSampleRate * 1.5 / 64.0;     // 732.4 Hz
    CHECK (dominantFrequency (r.bus[0], SoundChips::kSampleRate, expected * 0.9, expected * 1.1) == Catch::Approx (expected).epsilon (0.001));
    CHECK (r.rms (0) > 0.1);
    CHECK (r.rms (1) < r.rms (0) * 0.02);                   // pan A: nothing on B
    CHECK (r.rms (2) == 0.0);
}

TEST_CASE ("TG: layers of the same sample started one after the other play in phase", "[sound]")
{
    SoundChips s;
    const auto start = [&] (int voice, int pitch, std::uint32_t address = 1000)
    {
        setPitch (s, voice, pitch);
        setSample (s, voice, address, address + 500, address + 1000, true);
        keyOn (s, voice, true);
    };
    const auto offset = [&] { return s.voicePosition (0) - s.voicePosition (1); };

    start (0, 0x1383);
    Render (s, 40);                                         // 1.3 ms, as with the firmware

    SECTION ("same pitch: in phase, also while an LFO updates one voice after the other")
    {
        start (1, 0x1383);
        CHECK (offset() == 0.0);
        for (int i = 0; i < 50; ++i)
        {
            const int pitch = 0x1383 + ((i * 37) % 200) - 100;
            setPitch (s, i & 1, pitch);
            Render (s, 40);
            setPitch (s, 1 - (i & 1), pitch);
            Render (s, 600);
            REQUIRE (offset() == 0.0);
        }
    }
    SECTION ("detuned layers keep their own pitch")
    {
        start (1, 0x1390);
        setPitch (s, 0, 0x1384);
        CHECK (s.voicePitch (0) == 0x1384);
        CHECK (s.voicePitch (1) == 0x1390);
        Render (s, 40);
        CHECK (offset() != 0.0);
    }
    SECTION ("another key, another sample or a later note start at the start address")
    {
        start (1, 0x1800);
        CHECK (s.voicePosition (1) == Catch::Approx (1000));
        start (2, 0x1383, 5000);
        CHECK (s.voicePosition (2) == Catch::Approx (5000));
        Render (s, SoundChips::kLayerWindow);
        start (3, 0x1383);
        CHECK (s.voicePosition (3) == Catch::Approx (1000));
    }
    SECTION ("a voice reused for another note is no longer linked")
    {
        start (1, 0x1383);
        Render (s, 1000);
        keyOn (s, 1, false);
        start (1, 0x1383);
        setPitch (s, 0, 0x1400);
        CHECK (s.voicePitch (1) == 0x1383);
    }
}

TEST_CASE ("VDF: parameters ramp to their target by the slope, every sample", "[sound]")
{
    SoundChips s;
    vdf16 (s, 0x400, 5, 0x1000);
    vdf16 (s, 0x440, 5, 0x0100);
    Render (s, 1);
    CHECK (s.voiceAmplitude (5) == 0x100);                  // 1000h: immediate

    vdf16 (s, 0x400, 5, 0xFFFA);                            // -6 per sample
    vdf16 (s, 0x440, 5, 0x0000);
    Render (s, 10);
    CHECK (s.voiceAmplitude (5) == 0x100 - 60);
    Render (s, 100);
    CHECK (s.voiceAmplitude (5) == 0);                      // stops at the target

    vdf16 (s, 0x480, 5, 0x0020);                            // cutoff: +20h per sample
    vdf16 (s, 0x4C0, 5, 0x1FFF);
    Render (s, 4);
    CHECK (s.voiceCutoff (5) == 0x80);

    vdf16 (s, 0x400, 5, 0xFF00);                            // fast kill of 1FFF: 32 samples
    vdf16 (s, 0x440, 5, 0x1FFF);
    vdf16 (s, 0x400, 5, 0x1000);
    Render (s, 2);                                          // 1000h per sample: 0 -> 1FFF in 2 samples
    CHECK (s.voiceAmplitude (5) == 0x1FFF);
    vdf16 (s, 0x400, 5, 0xFF00);
    vdf16 (s, 0x440, 5, 0x0000);
    Render (s, 31);
    CHECK (s.voiceAmplitude (5) > 0);
    Render (s, 1);
    CHECK (s.voiceAmplitude (5) == 0);
}

TEST_CASE ("Pan: A/B balance at constant power, C, C+D and D outputs", "[sound]")
{
    SoundChips s;
    const auto pan = [&] (int value) { vdf16 (s, 0x300, 7, value); };

    pan (0x003F);  CHECK (s.voiceBusGain (7, 0) == Catch::Approx (1.0f));  CHECK (s.voiceBusGain (7, 1) == Catch::Approx (0.0f).margin (1e-6));
    pan (0x0FC0);  CHECK (s.voiceBusGain (7, 0) == Catch::Approx (0.0f).margin (1e-6));  CHECK (s.voiceBusGain (7, 1) == Catch::Approx (1.0f));
    pan (0x0B6D);                                           // 5:5
    const float a = s.voiceBusGain (7, 0), b = s.voiceBusGain (7, 1);
    CHECK (a * a + b * b == Catch::Approx (1.0f));
    CHECK (std::fabs (20 * std::log10 (a / b)) < 0.5);      // centred within 0.5 dB
    pan (0x1000);  CHECK (s.voiceBusGain (7, 2) == 1.0f);   CHECK (s.voiceBusGain (7, 0) == 0.0f);
    pan (0x2000);  CHECK (s.voiceBusGain (7, 3) == 1.0f);   CHECK (s.voiceBusGain (7, 2) == 0.0f);
    pan (0x3000);  CHECK (s.voiceBusGain (7, 2) == Catch::Approx (0.7071f));  CHECK (s.voiceBusGain (7, 3) == Catch::Approx (0.7071f));
}

TEST_CASE ("VDF: cutoff curve is exponential, index 0 closes the filter", "[sound]")
{
    SoundChips s;      // no mask ROM: fitted curve (H42)
    CHECK (s.cutoffHz (0) == 0.0);
    CHECK (s.cutoffHz (2) > 400.0);
    CHECK (s.cutoffHz (2) < 500.0);
    double previous = 0;
    for (int v = 2; v < 0x1FFF; v += 2)
    {
        CHECK (s.cutoffHz (v) >= previous);
        previous = s.cutoffHz (v);
    }
    // About 1790 register units per octave (the table index is the register >> 1).
    CHECK (std::log2 (s.cutoffHz (0x1400) / s.cutoffHz (0x0A00)) == Catch::Approx (0xA00 / 1791.0).epsilon (0.02));
}

// --- with the ROMs -------------------------------------------------------------------------
namespace {

std::vector<float> renderNote (const FirmwareImage& fw, const PcmRom& pcm, int note, double seconds)
{
    machine::M1Machine m (fw);
    m.setSoundRoms (&pcm);
    std::array<std::vector<float>, 4> bus;
    for (auto& b : bus) b.assign (size_t (SoundChips::kSampleRate), 0.0f);
    float* out[4] { bus[0].data(), bus[1].data(), bus[2].data(), bus[3].data() };
    const auto run = [&] (double s, std::vector<float>* keep)
    {
        for (int n = int (s * SoundChips::kSampleRate); n > 0; n -= SoundChips::kSampleRate)
        {
            const int k = std::min (n, SoundChips::kSampleRate);
            m.render (k, out);
            if (keep)
                for (int i = 0; i < k; ++i)
                    keep->push_back (bus[0][size_t (i)] + bus[1][size_t (i)] + bus[2][size_t (i)] + bus[3][size_t (i)]);
        }
    };
    run (3.0, nullptr);                      // boot to PROG mode (Init Prog)
    m.keyboard().keyDown (note, 100);
    std::vector<float> audio;
    run (seconds, &audio);
    return audio;
}

} // namespace

TEST_CASE ("Firmware + PCM: notes are audible, in tune with each other, and voices are released", "[sound][needs-rom]")
{
    std::string error;
    auto fw = std::make_unique<FirmwareImage> (FirmwareImage::load (ZA0_ROM_DIR, kFirmwareRev19, error));
    auto pcm = std::make_unique<PcmRom> (PcmRom::load (ZA0_ROM_DIR, error));
    if (! fw->isValid() || ! pcm->isValid()) SKIP ("ROM files not present");

    const auto a = renderNote (*fw, *pcm, 60, 0.6);
    const auto b = renderNote (*fw, *pcm, 64, 0.6);
    const std::vector<float> sa (a.begin() + 6000, a.end()), sb (b.begin() + 6000, b.end());

    double sum = 0;
    for (float x : sa) sum += double (x) * x;
    CHECK (std::sqrt (sum / double (sa.size())) > 0.003);     // audible (above -50 dBFS)

    const double fa = dominantFrequency (sa, SoundChips::kSampleRate, 100, 600);
    const double fb = dominantFrequency (sb, SoundChips::kSampleRate, fa * 1.15, fa * 1.4);
    CHECK (1200.0 * std::log2 (fb / fa) == Catch::Approx (400.0).margin (2.0));   // a major third, within 2 cents

    // After the release the firmware frees the voice: its amplitude reaches 0.
    machine::M1Machine m (*fw);
    m.setSoundRoms (pcm.get());
    std::array<std::vector<float>, 4> bus;
    for (auto& x : bus) x.assign (31250, 0.0f);
    float* out[4] { bus[0].data(), bus[1].data(), bus[2].data(), bus[3].data() };
    for (int i = 0; i < 3; ++i) m.render (31250, out);
    m.keyboard().keyDown (60, 100);
    m.render (31250 / 2, out);
    m.keyboard().keyUp (60);
    for (int i = 0; i < 8; ++i) m.render (31250, out);
    for (int v = 0; v < SoundChips::kVoices; ++v) CHECK (m.sound().voiceAmplitude (v) == 0);
}

TEST_CASE ("PCM ROM set: the mask ROM may be any of ic20, ic26 or ic30", "[sound][needs-rom]")
{
    namespace fs = std::filesystem;
    const fs::path source = fs::path (ZA0_ROM_DIR) / "korgm1p1";
    if (! fs::exists (source / "ic20.bin") || ! fs::exists (source / "ic36.bin")) SKIP ("ROM files not present");

    const fs::path dir = fs::temp_directory_path() / "za0-mask-rom-test";
    fs::remove_all (dir);
    fs::create_directories (dir);
    for (int ic = 36; ic <= 43; ++ic)
    {
        const auto name = "ic" + std::to_string (ic) + ".bin";
        fs::create_symlink (source / name, dir / name);
    }
    std::string error;

    fs::create_symlink (source / "ic20.bin", dir / "IC30.bin");        // only IC30, upper-case name
    auto rom = PcmRom::load (dir.string(), error);
    CHECK (rom.isValid());
    CHECK (error.empty());

    std::ofstream (dir / "ic20.bin", std::ios::binary) << std::string (0x10000, '\0');   // bad ic20 first
    fs::remove (dir / "IC30.bin");
    rom = PcmRom::load (dir.string(), error);
    CHECK_FALSE (rom.isValid());
    CHECK (error == "SHA-1 mismatch: ic20.bin");

    fs::create_symlink (source / "ic20.bin", dir / "ic26.bin");        // a good ic26 is used instead
    rom = PcmRom::load (dir.string(), error);
    CHECK (rom.isValid());

    fs::remove (dir / "ic20.bin");
    fs::remove (dir / "ic26.bin");
    rom = PcmRom::load (dir.string(), error);
    CHECK_FALSE (rom.isValid());
    CHECK (error.rfind ("Missing DSP mask ROM", 0) == 0);

    fs::remove_all (dir);
}
