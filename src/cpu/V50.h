// SPDX-License-Identifier: MIT
//
// NEC V50 (µPD70216): V30 core + on-chip peripherals.
//   ICU  interrupt controller   (8259A-compatible)
//   TCU  timer/counter unit     (8254-compatible, 3 channels)
//   SCU  serial control unit    (asynchronous subset of the 8251)
//   DMAU DMA controller         (µPD71071; registers only, transfers not emulated)
// plus the internal configuration registers at FFF0-FFFF.
//
// Wiring verified against the firmware (doc/re/hypotheses.md H1, H10-H12):
//   timer clock = CPU clock / prescaler (TCKS), SCU baud clock = TOUT1,
//   ICU IR0 = TOUT0, IR1 = SCU, IR2 = TOUT2, IR3..IR7 = external pins.
#pragma once

#include "cpu/V30.h"

#include <array>
#include <cstdint>
#include <deque>
#include <functional>

namespace za0::cpu {

// ---------------------------------------------------------------------------
class Icu8259
{
public:
    void reset();
    void write (int a0, std::uint8_t v);
    std::uint8_t read (int a0);

    /// Drives an interrupt request input.
    void setInput (int irq, bool level);

    /// True when an unmasked request of sufficient priority is pending.
    bool intPending() const;

    /// INTA sequence: returns the vector and moves the request to in-service.
    std::uint8_t acknowledge();

    std::uint8_t imr() const noexcept { return imr_; }
    std::uint8_t isr() const noexcept { return isr_; }
    std::uint8_t irr() const noexcept { return irr_; }

private:
    int highestPending() const;             // -1 if none
    int priorityRank (int irq) const noexcept { return (irq - lowest_ - 1) & 7; } // 0 = highest
    void eoi (int irq);

    std::uint8_t irr_ = 0, isr_ = 0, imr_ = 0, inputs_ = 0;
    std::uint8_t icw1_ = 0, icw2_ = 0, icw4_ = 0;
    int initStep_ = 0;                      // 0 = operational, 2..4 = expecting ICWn
    bool levelTriggered_ = false;
    bool readIsr_ = false, poll_ = false, specialMask_ = false, rotateAeoi_ = false;
    int lowest_ = 7;                        // lowest-priority level (rotation)
};

// ---------------------------------------------------------------------------
class Tcu8254
{
public:
    using OutCallback = std::function<void (int channel, bool level)>;

    void reset();
    void write (int reg, std::uint8_t v);   // reg 0..2 counters, 3 control
    std::uint8_t read (int reg);

    /// Advances every counter by `ticks` counter clocks. Clocks that only decrement a counter
    /// are applied in bulk; the result is identical to tickExact().
    void tick (int ticks);
    /// Reference implementation, one clock at a time (used by the tests).
    void tickExact (int ticks);
    /// Number of upcoming clocks that change nothing but the counters' values (no OUT change,
    /// no reload): the owner may defer them and apply them later in one tick() call.
    int quietClocks() const noexcept;

    bool out (int ch) const noexcept { return c_[std::size_t (ch)].out; }
    /// Programmed reload value of a counter (0 means 65536, or 10000 in BCD).
    std::uint32_t reloadValue (int ch) const noexcept;
    int mode (int ch) const noexcept { return c_[std::size_t (ch)].mode; }

    void setOutCallback (OutCallback cb) { onOut_ = std::move (cb); }
    /// A counter whose OUT edges nobody observes (only its final state matters) is advanced
    /// arithmetically in modes 2 and 3, whatever the number of clocks.
    void setEdgesObserved (int ch, bool observed) { observed_[std::size_t (ch)] = observed; }

private:
    struct Counter
    {
        int mode = 0, rw = 3;
        bool bcd = false;
        std::uint16_t cr = 0, ce = 0;
        bool out = true;
        bool loadPending = false;   // CR -> CE on next clock
        bool counting = false;
        bool writeMsbNext = false, readMsbNext = false;
        bool latched = false, statusLatched = false;
        std::uint16_t latch = 0;
        std::uint8_t status = 0;
        bool nullCount = true;
        bool halfToggle = false;    // mode 3 phase
    };

    void setOut (int ch, bool v);
    void loaded (int ch);
    void clockOne (int ch);
    int quietClocks (int ch) const noexcept;
    void skipPeriodic (int ch, int clocks);
    std::uint16_t decrement (const Counter& c, std::uint16_t v, int by) const;

    std::array<Counter, 3> c_ {};
    std::array<bool, 3> observed_ { true, true, true };
    OutCallback onOut_;
};

// ---------------------------------------------------------------------------
class Scu
{
public:
    using TxCallback = std::function<void (std::uint8_t)>;
    using IrqCallback = std::function<void (bool)>;

    void reset();
    void write (int reg, std::uint8_t v);   // reg 0 STB, 1 SCM, 2 SMD, 3 SIMK
    std::uint8_t read (int reg);            // reg 0 SRB, 1 SST, 2 SMD, 3 SIMK

    /// Advances by `cpuClocks`. `bitClocks` = CPU clocks per serial bit (0 = no baud clock).
    void advance (int cpuClocks, int bitClocks);

    /// Queues a byte arriving on the RxD line (it is received after one character time).
    void receive (std::uint8_t b) { rxLine_.push_back (b); }
    std::size_t rxQueued() const noexcept { return rxLine_.size(); }

    void setTxCallback (TxCallback cb) { onTx_ = std::move (cb); }
    void setIrqCallback (IrqCallback cb) { onIrq_ = std::move (cb); }

    int baudFactor() const noexcept;        // 1, 16 or 64 (from SMD)
    int bitsPerCharacter() const noexcept;  // start + data + parity + stop

private:
    void updateIrq();

    std::uint8_t mode_ = 0, command_ = 0, simk_ = 0x03;
    std::uint8_t rxBuffer_ = 0, txBuffer_ = 0, txShiftByte_ = 0;
    bool rxReady_ = false, txReady_ = true, txShifting_ = false, txPendingByte_ = false;
    bool overrun_ = false, framing_ = false, parityErr_ = false;
    std::int64_t txClock_ = 0, rxClock_ = 0;
    std::deque<std::uint8_t> rxLine_;
    bool rxBusy_ = false;
    std::uint8_t rxShift_ = 0;
    bool irq_ = false;
    TxCallback onTx_;
    IrqCallback onIrq_;
};

// ---------------------------------------------------------------------------
class V50 final : private Bus
{
public:
    /// `external` provides memory and every I/O port not claimed by an on-chip peripheral.
    explicit V50 (Bus& external);

    void reset();

    /// Runs for at least `cycles` CPU clocks; returns the clocks executed.
    std::int64_t run (std::int64_t cycles);

    /// External interrupt pins (IR3..IR7, and IR2 if not used by TOUT2).
    void setExternalIrq (int irq, bool level) { icu_.setInput (irq, level); }
    void raiseNmi() { cpu_.raiseNmi(); }

    V30& cpu() noexcept { return cpu_; }
    Icu8259& icu() noexcept { return icu_; }
    Tcu8254& tcu() noexcept { syncTimers(); return tcu_; }
    Scu& scu() noexcept { return scu_; }

    /// Internal configuration register (FFF0-FFFF).
    std::uint8_t configRegister (std::uint16_t port) const noexcept { return cfg_[port & 15]; }

    /// CPU clocks per timer clock, from TCKS bits 1-0.
    int timerPrescaler() const noexcept { return 2 << (cfg_[0] & 3); }
    /// Applies the deferred timer clocks (before the timers are read or written).
    void syncTimers()
    {
        if (pendingTicks_ > 0) { tcu_.tick (pendingTicks_); pendingTicks_ = 0; }
        quietTicks_ = tcu_.quietClocks();
    }

private:
    // Bus seen by the V30 core.
    std::uint8_t memRead8 (std::uint32_t a) override { return ext_.memRead8 (a); }
    void memWrite8 (std::uint32_t a, std::uint8_t v) override { ext_.memWrite8 (a, v); }
    std::uint16_t memRead16 (std::uint32_t a) override { return ext_.memRead16 (a); }
    void memWrite16 (std::uint32_t a, std::uint16_t v) override { ext_.memWrite16 (a, v); }
    std::uint8_t ioRead8 (std::uint16_t port) override;
    void ioWrite8 (std::uint16_t port, std::uint8_t v) override;
    std::uint16_t ioRead16 (std::uint16_t port) override;
    void ioWrite16 (std::uint16_t port, std::uint16_t v) override;
    std::uint8_t interruptAcknowledge() override { return icu_.acknowledge(); }

    enum class Unit { None, Icu, Tcu, Scu, Dmau, Config };
    Unit decode (std::uint16_t port, int& reg) const noexcept;
    void advancePeripherals (int cycles);

    Bus& ext_;
    V30 cpu_;
    Icu8259 icu_;
    Tcu8254 tcu_;
    int pendingTicks_ = 0;      // timer clocks not yet applied (all quiet, see syncTimers)
    int quietTicks_ = 0;        // timer clocks that may be deferred
    Scu scu_;
    std::array<std::uint8_t, 16> cfg_ {};
    std::array<std::uint8_t, 16> dmau_ {};
    int prescaleAcc_ = 0;
};

} // namespace za0::cpu
