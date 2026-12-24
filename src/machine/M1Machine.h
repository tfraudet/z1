// SPDX-License-Identifier: MIT
//
// The emulated main board (KLM-1266): V50 CPU, RAM, ROM, card slot, PPI (LCD,
// switches, LEDs), ADC, keyboard scanner and the sound chips' register files.
// See doc/re/io-map.md and doc/re/memory-map.md for the address maps.
#pragma once

#include "Hd44780.h"
#include "cpu/V50.h"
#include "rom/PcmRom.h"
#include "rom/RomSet.h"
#include "sound/Mde.h"
#include "sound/OutputStage.h"
#include "sound/SoundChips.h"

#include <array>
#include <cstdint>
#include <deque>
#include <functional>
#include <vector>

namespace za0::machine {

/// Observer for reverse engineering and tests. Not called on the hot path when unset.
class Probe
{
public:
    virtual ~Probe() = default;
    virtual void ioAccess (std::uint16_t port, std::uint8_t value, bool write) = 0;
    virtual void memAccess (std::uint32_t address, std::uint8_t value, bool write) = 0;
};

/// Keyboard scanner MB87484: FIFO of key events, IRQ on INTP3 while not empty.
class KeyScanner
{
public:
    void reset() { fifo_.clear(); }

    /// note: MIDI note 36-96 (61 keys, C2-C7). velocity: 1-127.
    void keyDown (int note, int velocity);
    void keyUp (int note);

    bool irq() const noexcept { return ! fifo_.empty(); }
    std::uint8_t read (int reg);
    void write (int reg, std::uint8_t v);

    /// Reads the firmware's key-code and velocity tables (F75C:0024 and F75C:00A4).
    void loadTables (const FirmwareImage& fw);
    /// Scanner key code for a MIDI note, -1 if out of range.
    int keyCode (int note) const noexcept;
    /// Largest scanner time value whose velocity (through the firmware table) is >= `velocity`.
    std::uint8_t timeForVelocity (int velocity) const noexcept;

private:
    struct Event { std::uint8_t key, time; };
    std::deque<Event> fifo_;
    std::array<std::uint8_t, 8> regs_ {};
    std::array<std::int16_t, 128> keyCodes_ {};     // MIDI note -> scanner code
    std::array<std::uint8_t, 128> velocity_ {};     // scanner time -> MIDI velocity
};

class M1Machine final : private cpu::Bus
{
public:
    static constexpr int kCpuClock = 8'000'000;

    // Selection in the battery RAM (physical addresses = DS offset - 8A40). The firmware
    // keeps the mode across a power cycle but selects program/combination 00 again.
    static constexpr std::size_t kRamMode = 0x0B11;      // DS:9551, 0 = COMBI, 2 = PROG, 4 = GLOBAL
    static constexpr std::size_t kRamProgram = 0x143C;   // DS:9E7C, current program 0-99
    static constexpr std::size_t kRamCombi = 0x1457;     // DS:9E97, current combination 0-99
    enum Mode { ModeCombi = 0, ModeProg = 2 };
    static constexpr std::size_t kRamSize = 0x10000;
    static constexpr std::size_t kCardSize = 0x8000;

    /// Switch matrix: 7 columns (PA0-2) x 6 rows (PB0-5). code = column * 8 + row.
    static constexpr int kSwitchColumns = 7;
    static constexpr int kSwitchRows = 6;

    /// ADC channels (see doc/re/io-map.md).
    enum AdcChannel { AdcPitch = 0, AdcModulation = 1, AdcAftertouch = 2, AdcPedal1 = 3, AdcPedal2 = 4,
                      AdcValue = 5, AdcBattery = 6, AdcCount = 8 };

    explicit M1Machine (const FirmwareImage& firmware);

    /// Power-on reset. Battery-backed RAM keeps its content.
    void reset();
    /// Runs the machine for `clocks` CPU clocks. Returns the clocks actually executed.
    std::int64_t run (std::int64_t clocks);
    /// Executes one instruction (or interrupt entry). Used by tracing tools.
    int step();

    std::uint64_t clock() const noexcept { return clock_; }

    // --- user interface ---
    void setSwitch (int code, bool pressed);
    bool switchPressed (int code) const noexcept;
    void setAdc (int channel, std::uint8_t value) { adc_[std::size_t (channel & 7)] = value; }
    std::uint8_t adc (int channel) const noexcept { return adc_[std::size_t (channel & 7)]; }
    KeyScanner& keyboard() noexcept { return scanner_; }
    const Hd44780& lcd() const noexcept { return lcd_; }
    /// LEDs: 3 multiplexed groups (PC0-2 select, active low) of 5 LEDs (PC3-7).
    /// Bit (group * 5 + n) = LED n of group `group`.
    std::uint16_t leds() const noexcept { return leds_; }
    /// Damper footswitch on PB7 (pressed = contact closed = 0).
    void setDamper (bool pressed) { damper_ = pressed; }

    // --- MIDI ---
    void midiIn (std::uint8_t byte) { v50_.scu().receive (byte); }
    void setMidiOut (std::function<void (std::uint8_t)> cb) { midiOut_ = std::move (cb); }

    // --- persistent state ---
    std::vector<std::uint8_t>& ram() noexcept { return ram_; }
    const std::vector<std::uint8_t>& ram() const noexcept { return ram_; }
    void clearRam();

    /// Card slot: empty by default. A RAM card is writable; a ROM card (or a RAM card with its
    /// protect switch on) ignores writes, which the firmware reports as a protected card.
    void insertCard (std::vector<std::uint8_t> image, bool writable);
    void removeCard();
    bool cardInserted() const noexcept { return ! card_.empty(); }
    bool cardWritable() const noexcept { return cardWritable_; }
    const std::vector<std::uint8_t>& card() const noexcept { return card_; }
    /// True if the card content differs from what it was at insertion / the last clear. The
    /// firmware writes and restores card bytes on its own (RAM/ROM probe), so this compares the
    /// content rather than flagging writes.
    bool cardModified() const noexcept { return card_ != cardSaved_; }
    void clearCardModified() { cardSaved_ = card_; }

    // --- sound chips (register files; semantics in doc/re/tg-registers.md) ---
    // Ports 0200-04FF: VDF1 (0200-02FF), pan/bus (0300-033F), VDF2 (0400-04FF):
    //   16-bit registers written as two bytes (low at p, high at p+2), one per voice at a step of 4.
    // Ports 1000-13FF: TG (PCM address generator): pitch, sample addresses, key-on, status.
    /// Byte written at port 0200 + 2i (i = 0-0x17F).
    const std::array<std::uint8_t, 0x180>& vdfRegisters() const noexcept { return vdf_; }
    /// Byte written at port 1000 + 2i (i = 0-0x1FF).
    const std::array<std::uint8_t, 0x200>& tgRegisters() const noexcept { return tg_; }
    std::function<void (std::uint16_t port, std::uint8_t value)> onSoundWrite;
    /// Overrides the value read from the sound chips (tools and tests). When not set the
    /// sound chip model answers: TG 1200+2v bit 0 = "sample still playing" (H30), every
    /// other sound port reads 0 (never busy). Without render() the generators do not
    /// move, so the status is the key-on latch.
    std::function<std::uint8_t (std::uint16_t port)> onSoundRead;

    /// The sound chip model (TG, VDF1/2, pan). Its ROMs are set with setSoundRoms().
    sound::SoundChips& sound() noexcept { return sound_; }
    /// Wave ROM and DSP mask ROM; `pcm` must outlive the machine (nullptr = silent).
    void setSoundRoms (const PcmRom* pcm);
    /// The effects processor, fed by the buses and programmed by the firmware.
    sound::Mde& mde() noexcept { return mdeUnit_; }
    /// Runs the machine for `samples` sound chip samples (31.25 kHz, 256 CPU clocks each),
    /// interleaving the CPU and the sound chips. Writes the four analog outputs (1/L, 2/R, 3, 4:
    /// MDE, 16-bit DAC, 24 dB/oct filter, full scale ±1) into outputs[0..3] and, if `buses`
    /// is not null, the buses A, B, C, D into buses[0..3].
    void render (int samples, float* const* outputs, float* const* buses = nullptr);

    /// Bus level at the MDE inputs, relative to the sound chip buses (H51). Calibrated so that
    /// no factory program reaches the DAC full scale with a 6-note chord at velocity 127
    /// (loudest: Drums #2 at -0.1 dBFS, median peak -8 dBFS).
    static constexpr float kMdeInputGain = 0.125f;

    cpu::V50& v50() noexcept { return v50_; }
    void setProbe (Probe* p) noexcept { probe_ = p; }
    std::uint32_t pc() const noexcept;
    /// Side-effect free memory read (RAM, ROM, card), for debuggers and disassemblers.
    std::uint8_t peek (std::uint32_t address) const noexcept;

private:
    // cpu::Bus
    std::uint8_t memRead8 (std::uint32_t a) override;
    void memWrite8 (std::uint32_t a, std::uint8_t v) override;
    std::uint8_t ioRead8 (std::uint16_t port) override;
    void ioWrite8 (std::uint16_t port, std::uint8_t v) override;

    std::uint8_t ppiRead (int reg);
    void ppiWrite (int reg, std::uint8_t v);
    void updateIrqs();

    const FirmwareImage& fw_;
    cpu::V50 v50_;
    std::vector<std::uint8_t> ram_ = std::vector<std::uint8_t> (kRamSize, 0);
    std::vector<std::uint8_t> card_;
    bool cardWritable_ = false;
    std::vector<std::uint8_t> cardSaved_;   // content at insertion / last clearCardModified()

    // PPI CXD1095Q: ports A-E, then direction registers (reg 6: PA-PD nibbles, reg 7: PE).
    std::array<std::uint8_t, 8> ppi_ {};
    std::uint8_t lcdReadLatch_ = 0;
    Hd44780 lcd_;
    std::array<std::uint8_t, kSwitchColumns> switchRows_ {};   // bit set = pressed
    std::array<std::uint8_t, 8> adc_ {};
    std::uint8_t adcResult_ = 0;
    std::uint16_t leds_ = 0;
    bool damper_ = false;
    KeyScanner scanner_;

    std::array<std::uint8_t, 0x180> vdf_ {};
    std::array<std::uint8_t, 0x200> tg_ {};
    std::array<std::uint8_t, 8> mde_ {};
    sound::SoundChips sound_;
    sound::Mde mdeUnit_;
    sound::OutputStage outputStage_;
    std::int64_t clockDebt_ = 0;

    std::function<void (std::uint8_t)> midiOut_;
    Probe* probe_ = nullptr;
    std::uint64_t clock_ = 0;
};

} // namespace za0::machine
