// SPDX-License-Identifier: MIT
#include "cpu/V50.h"

#include <algorithm>

namespace za0::cpu {

// ===========================================================================
// ICU (8259A-compatible)
// ===========================================================================
void Icu8259::reset()
{
    irr_ = isr_ = imr_ = inputs_ = 0;
    icw1_ = icw2_ = icw4_ = 0;
    initStep_ = 0;
    levelTriggered_ = readIsr_ = poll_ = specialMask_ = rotateAeoi_ = false;
    lowest_ = 7;
}

int Icu8259::highestPending() const
{
    const std::uint8_t req = std::uint8_t (irr_ & ~imr_);
    if (req == 0)
        return -1;

    // Priority ceiling set by the highest in-service level (ignored in special mask mode).
    int ceiling = 8;
    if (! specialMask_)
        for (int i = 0; i < 8; ++i)
            if (isr_ & (1 << i))
                ceiling = std::min (ceiling, priorityRank (i));

    int best = -1, bestRank = 8;
    for (int i = 0; i < 8; ++i)
    {
        if (! (req & (1 << i))) continue;
        if (specialMask_ && (isr_ & (1 << i))) continue;
        const int r = priorityRank (i);
        if (r < bestRank && r < ceiling) { best = i; bestRank = r; }
    }
    return best;
}

bool Icu8259::intPending() const
{
    return initStep_ == 0 && highestPending() >= 0;
}

std::uint8_t Icu8259::acknowledge()
{
    const int irq = highestPending();
    if (irq < 0)
        return std::uint8_t ((icw2_ & 0xF8) | 7);   // spurious interrupt: IR7

    const auto bit = std::uint8_t (1 << irq);
    if (icw4_ & 0x02)                                // automatic EOI
    {
        if (rotateAeoi_) lowest_ = irq;
    }
    else isr_ |= bit;

    if (! levelTriggered_)
        irr_ = std::uint8_t (irr_ & ~bit);
    return std::uint8_t ((icw2_ & 0xF8) | irq);
}

void Icu8259::setInput (int irq, bool level)
{
    const auto bit = std::uint8_t (1 << (irq & 7));
    const bool was = inputs_ & bit;

    if (level)
    {
        if (levelTriggered_ || ! was) irr_ |= bit;
        inputs_ |= bit;
    }
    else
    {
        if (levelTriggered_) irr_ = std::uint8_t (irr_ & ~bit);
        inputs_ = std::uint8_t (inputs_ & ~bit);
    }
}

void Icu8259::eoi (int irq)
{
    if (irq >= 0)
        isr_ = std::uint8_t (isr_ & ~(1 << irq));
}

void Icu8259::write (int a0, std::uint8_t v)
{
    if (a0 == 0)
    {
        if (v & 0x10)                   // ICW1
        {
            icw1_ = v;
            levelTriggered_ = v & 0x08;
            imr_ = isr_ = 0;
            irr_ = levelTriggered_ ? inputs_ : 0;
            lowest_ = 7;
            specialMask_ = readIsr_ = poll_ = false;
            if (! (v & 0x01)) icw4_ = 0;
            initStep_ = 2;
        }
        else if (v & 0x08)              // OCW3
        {
            if (v & 0x04) poll_ = true;
            if (v & 0x02) readIsr_ = v & 0x01;
            if (v & 0x40) specialMask_ = v & 0x20;
        }
        else                            // OCW2
        {
            const int level = v & 7;
            auto highestInService = [this]
            {
                int best = -1, bestRank = 8;
                for (int i = 0; i < 8; ++i)
                    if ((isr_ & (1 << i)) && priorityRank (i) < bestRank) { best = i; bestRank = priorityRank (i); }
                return best;
            };

            switch (v >> 5)
            {
                case 1: eoi (highestInService()); break;                              // non-specific EOI
                case 3: eoi (level); break;                                           // specific EOI
                case 5: { const int i = highestInService(); eoi (i); if (i >= 0) lowest_ = i; break; }
                case 4: rotateAeoi_ = true; break;
                case 0: rotateAeoi_ = false; break;
                case 7: eoi (level); lowest_ = level; break;                          // rotate on specific EOI
                case 6: lowest_ = level; break;                                       // set priority
                default: break;
            }
        }
        return;
    }

    switch (initStep_)
    {
        case 2:
            icw2_ = v;
            initStep_ = (icw1_ & 0x02) ? ((icw1_ & 0x01) ? 4 : 0) : 3;
            break;
        case 3:
            initStep_ = (icw1_ & 0x01) ? 4 : 0;      // ICW3: cascading not used
            break;
        case 4:
            icw4_ = v;
            initStep_ = 0;
            break;
        default:
            imr_ = v;                               // OCW1
            break;
    }
}

std::uint8_t Icu8259::read (int a0)
{
    if (a0 != 0)
        return imr_;

    if (poll_)
    {
        poll_ = false;
        const int irq = highestPending();
        if (irq < 0) return 0;
        isr_ |= std::uint8_t (1 << irq);
        if (! levelTriggered_) irr_ = std::uint8_t (irr_ & ~(1 << irq));
        return std::uint8_t (0x80 | irq);
    }
    return readIsr_ ? isr_ : irr_;
}

// ===========================================================================
// TCU (8254-compatible)
// ===========================================================================
void Tcu8254::reset()
{
    for (int i = 0; i < 3; ++i)
    {
        c_[std::size_t (i)] = Counter {};
        setOut (i, true);
    }
}

std::uint32_t Tcu8254::reloadValue (int ch) const noexcept
{
    const auto& c = c_[std::size_t (ch)];
    if (c.bcd)
    {
        const std::uint32_t v = (c.cr & 15) + ((c.cr >> 4) & 15) * 10 + ((c.cr >> 8) & 15) * 100 + ((c.cr >> 12) & 15) * 1000;
        return v == 0 ? 10000 : v;
    }
    return c.cr == 0 ? 65536 : c.cr;
}

void Tcu8254::setOut (int ch, bool v)
{
    auto& c = c_[std::size_t (ch)];
    if (c.out == v) return;
    c.out = v;
    if (onOut_) onOut_ (ch, v);
}

std::uint16_t Tcu8254::decrement (const Counter& c, std::uint16_t v, int by) const
{
    if (! c.bcd)
        return std::uint16_t (v - by);

    int d = (v & 15) + ((v >> 4) & 15) * 10 + ((v >> 8) & 15) * 100 + ((v >> 12) & 15) * 1000;
    d = (d - by + 10000) % 10000;
    return std::uint16_t ((d % 10) | ((d / 10 % 10) << 4) | ((d / 100 % 10) << 8) | ((d / 1000) << 12));
}

void Tcu8254::loaded (int ch)
{
    auto& c = c_[std::size_t (ch)];
    c.nullCount = true;
    switch (c.mode)
    {
        case 0: setOut (ch, false); c.loadPending = true; c.counting = false; break;
        case 4: c.loadPending = true; c.counting = false; break;
        case 2: case 3: if (! c.counting) c.loadPending = true; break;   // else used at next reload
        default: break;                                                   // 1, 5: gate-triggered
    }
}

void Tcu8254::write (int reg, std::uint8_t v)
{
    if (reg == 3)
    {
        const int sc = v >> 6;
        if (sc == 3)                    // read-back command
        {
            for (int i = 0; i < 3; ++i)
            {
                if (! (v & (2 << i))) continue;
                auto& c = c_[std::size_t (i)];
                if (! (v & 0x20) && ! c.latched) { c.latch = c.ce; c.latched = true; }
                if (! (v & 0x10) && ! c.statusLatched)
                {
                    c.status = std::uint8_t ((c.out ? 0x80 : 0) | (c.nullCount ? 0x40 : 0) | (c.rw << 4) | (c.mode << 1) | (c.bcd ? 1 : 0));
                    c.statusLatched = true;
                }
            }
            return;
        }

        auto& c = c_[std::size_t (sc)];
        const int rw = (v >> 4) & 3;
        if (rw == 0)                    // counter latch command
        {
            if (! c.latched) { c.latch = c.ce; c.latched = true; }
            return;
        }

        int mode = (v >> 1) & 7;
        if (mode > 5) mode -= 4;
        c.mode = mode;
        c.rw = rw;
        c.bcd = v & 1;
        c.writeMsbNext = c.readMsbNext = false;
        c.latched = c.statusLatched = false;
        c.counting = c.loadPending = false;
        c.nullCount = true;
        c.halfToggle = false;
        setOut (sc, mode != 0);
        return;
    }

    auto& c = c_[std::size_t (reg)];
    switch (c.rw)
    {
        case 1: c.cr = v; break;
        case 2: c.cr = std::uint16_t (v << 8); break;
        default:
            if (! c.writeMsbNext)
            {
                c.cr = std::uint16_t ((c.cr & 0xFF00) | v);
                c.writeMsbNext = true;
                if (c.mode == 0) c.counting = false;    // writing the LSB stops the count
                return;
            }
            c.cr = std::uint16_t ((c.cr & 0x00FF) | (v << 8));
            c.writeMsbNext = false;
            break;
    }
    loaded (reg);
}

std::uint8_t Tcu8254::read (int reg)
{
    if (reg == 3) return 0xFF;
    auto& c = c_[std::size_t (reg)];

    if (c.statusLatched)
    {
        c.statusLatched = false;
        return c.status;
    }

    const std::uint16_t v = c.latched ? c.latch : c.ce;
    std::uint8_t r;
    switch (c.rw)
    {
        case 1: r = std::uint8_t (v); c.latched = false; break;
        case 2: r = std::uint8_t (v >> 8); c.latched = false; break;
        default:
            if (! c.readMsbNext) { r = std::uint8_t (v); c.readMsbNext = true; }
            else { r = std::uint8_t (v >> 8); c.readMsbNext = false; c.latched = false; }
            break;
    }
    return r;
}

void Tcu8254::clockOne (int ch)
{
    auto& c = c_[std::size_t (ch)];

    if (c.loadPending)
    {
        c.loadPending = false;
        c.counting = true;
        c.nullCount = false;
        c.ce = c.cr;
        if (c.mode == 3 && (reloadValue (ch) & 1)) c.ce = decrement (c, c.ce, -1); // odd: high half is longer
        return;
    }
    if (! c.counting) return;

    switch (c.mode)
    {
        case 0:
            c.ce = decrement (c, c.ce, 1);
            if (c.ce == 0) setOut (ch, true);
            break;

        case 2:
        {
            const auto v = decrement (c, c.ce, 1);
            if (v == 0) { c.ce = c.cr; c.nullCount = false; setOut (ch, true); }
            else { c.ce = v; if (v == 1) setOut (ch, false); }
            break;
        }

        case 3:
        {
            const auto v = decrement (c, c.ce, 2);
            if (v == 0)     // CE always starts even, so it lands exactly on 0
            {
                const bool nowHigh = ! c.out;
                setOut (ch, nowHigh);
                c.ce = c.cr;
                c.nullCount = false;
                const bool odd = reloadValue (ch) & 1;
                if (odd) c.ce = decrement (c, c.ce, nowHigh ? -1 : 1);
            }
            else c.ce = v;
            break;
        }

        case 4:
            if (! c.out) setOut (ch, true);
            c.ce = decrement (c, c.ce, 1);
            if (c.ce == 0) setOut (ch, false);
            break;

        default: // modes 1 and 5 need a gate trigger (GATE inputs not connected)
            break;
    }
}

void Tcu8254::tickExact (int ticks)
{
    for (int t = 0; t < ticks; ++t)
        for (int ch = 0; ch < 3; ++ch)
            clockOne (ch);
}

int Tcu8254::quietClocks (int ch) const noexcept
{
    // Clocks that only decrement CE (binary count, no output change, no reload): they can be
    // applied in one subtraction. The clock that triggers an event goes through clockOne().
    const auto& c = c_[std::size_t (ch)];
    if (c.loadPending || c.bcd) return 0;
    if (! c.counting) return 1 << 30;                 // clocks are ignored until a count is loaded
    if (! observed_[std::size_t (ch)] && (c.mode == 2 || c.mode == 3)) return 1 << 30;   // skipPeriodic
    const int ce = c.ce == 0 ? 65536 : c.ce;
    switch (c.mode)
    {
        case 0: return c.out ? 1 << 30 : ce - 1;      // after the terminal count nothing changes
        case 2: return ce > 2 ? ce - 2 : 0;           // events when CE reaches 1 and 0
        case 3: return ce / 2 - 1;                    // CE is even, decremented by 2 down to 0
        case 4: return c.out ? ce - 1 : 0;            // out low for one clock after the count
        default: return 1 << 30;                      // modes 1 and 5: no gate, never counting
    }
}

int Tcu8254::quietClocks() const noexcept
{
    return std::min ({ quietClocks (0), quietClocks (1), quietClocks (2) });
}

void Tcu8254::skipPeriodic (int ch, int clocks)
{
    // Same end state as `clocks` calls of clockOne() for a binary mode 2 or 3 counter, without
    // reporting the intermediate OUT edges (nobody observes them).
    auto& c = c_[std::size_t (ch)];
    const int n0 = int (reloadValue (ch));
    long long n = clocks;
    int ce = c.ce == 0 ? 65536 : c.ce;
    bool out = c.out;
    if (c.mode == 2)
    {
        // CE counts down to 1 (OUT low for that clock), then reloads N with OUT high.
        if (n < ce) ce -= int (n);
        else
        {
            n = (n - ce) % n0;
            ce = n0 - int (n);
            c.nullCount = false;
            out = true;
        }
        if (ce == 1) out = false;
    }
    else
    {
        // Square wave: CE goes down by 2 to 0, then OUT toggles and CE reloads (N+1 for the
        // high half and N-1 for the low half when N is odd).
        const bool odd = n0 & 1;
        const auto start = [&] (bool high) { return odd ? (high ? n0 + 1 : n0 - 1) : n0; };
        const int hi = start (true) / 2, lo = start (false) / 2;
        if (lo == 0) { for (long long i = 0; i < n; ++i) clockOne (ch); return; }   // N = 1
        if (n < ce / 2) ce -= int (2 * n);
        else
        {
            n -= ce / 2;
            out = ! out;
            n %= (hi + lo);                       // a full period leaves OUT unchanged
            while (n >= (out ? hi : lo)) { n -= (out ? hi : lo); out = ! out; }
            ce = start (out) - int (2 * n);
            c.nullCount = false;
        }
    }
    c.ce = std::uint16_t (ce);
    setOut (ch, out);
}

void Tcu8254::tick (int ticks)
{
    for (int ch = 0; ch < 3; ++ch)
    {
        auto& c = c_[std::size_t (ch)];
        for (int left = ticks; left > 0;)
        {
            const int quiet = std::min (quietClocks (ch), left);
            if (quiet > 0)
            {
                if (! observed_[std::size_t (ch)] && (c.mode == 2 || c.mode == 3) && ! c.loadPending && c.counting && ! c.bcd)
                    skipPeriodic (ch, quiet);
                else if (c.counting && (c.mode == 0 || c.mode == 2 || c.mode == 3 || c.mode == 4))
                    c.ce = std::uint16_t (c.ce - (c.mode == 3 ? 2 * quiet : quiet));
                left -= quiet;
                continue;
            }
            clockOne (ch);
            --left;
        }
    }
}

// ===========================================================================
// SCU (asynchronous serial)
// ===========================================================================
void Scu::reset()
{
    mode_ = command_ = 0;
    simk_ = 0x03;
    rxBuffer_ = txBuffer_ = 0;
    rxReady_ = txShifting_ = txPendingByte_ = false;
    txReady_ = true;
    overrun_ = framing_ = parityErr_ = false;
    txClock_ = rxClock_ = 0;
    rxLine_.clear();
    rxBusy_ = false;
    irq_ = false;
    if (onIrq_) onIrq_ (false);
}

int Scu::baudFactor() const noexcept
{
    switch (mode_ & 3)
    {
        case 2: return 16;
        case 3: return 64;
        default: return 1;
    }
}

int Scu::bitsPerCharacter() const noexcept
{
    const int data = 5 + ((mode_ >> 2) & 3);
    const int parity = (mode_ & 0x10) ? 1 : 0;
    const int stop = (mode_ >> 6) == 3 ? 2 : 1;
    return 1 + data + parity + stop;
}

void Scu::updateIrq()
{
    const bool rxEnabled = command_ & 0x04;
    const bool txEnabled = command_ & 0x01;
    const bool irq = (rxReady_ && rxEnabled && ! (simk_ & 0x01)) || (txReady_ && txEnabled && ! (simk_ & 0x02));
    if (irq != irq_)
    {
        irq_ = irq;
        if (onIrq_) onIrq_ (irq);
    }
}

void Scu::write (int reg, std::uint8_t v)
{
    switch (reg)
    {
        case 0: // STB
            if (! txShifting_ && (command_ & 0x01))
            {
                txShifting_ = true;
                txShiftByte_ = v;
                txClock_ = -1;              // start time is set by the next advance()
            }
            else
            {
                txBuffer_ = v;
                txPendingByte_ = true;
                txReady_ = false;
            }
            break;
        case 1: // SCM
            command_ = v;
            if (v & 0x10) overrun_ = framing_ = parityErr_ = false;   // error reset
            break;
        case 2: mode_ = v; break;           // SMD
        default: simk_ = v; break;          // SIMK
    }
    updateIrq();
}

std::uint8_t Scu::read (int reg)
{
    switch (reg)
    {
        case 0:
            rxReady_ = false;
            updateIrq();
            return rxBuffer_;
        case 1:
            return std::uint8_t ((txReady_ ? 0x01 : 0) | (rxReady_ ? 0x02 : 0)
                                 | ((! txShifting_ && ! txPendingByte_) ? 0x04 : 0)
                                 | (parityErr_ ? 0x08 : 0) | (overrun_ ? 0x10 : 0) | (framing_ ? 0x20 : 0));
        case 2: return mode_;
        default: return simk_;
    }
}

void Scu::advance (int cpuClocks, int bitClocks)
{
    // Idle line: nothing to shift. The interrupt request only changes on register accesses
    // (which update it) or when a character completes.
    if (bitClocks <= 0 || (! txShifting_ && ! rxBusy_ && rxLine_.empty()))
        return;
    const std::int64_t charClocks = std::int64_t (bitClocks) * bitsPerCharacter();

    // --- transmitter ---
    if (txShifting_)
    {
        if (txClock_ < 0) txClock_ = charClocks;
        txClock_ -= cpuClocks;
        if (txClock_ <= 0)
        {
            if (onTx_) onTx_ (txShiftByte_);
            txShifting_ = false;
            if (txPendingByte_)
            {
                txShiftByte_ = txBuffer_;
                txPendingByte_ = false;
                txShifting_ = true;
                txReady_ = true;
                txClock_ += charClocks;
            }
        }
    }

    // --- receiver: bytes queued on the line arrive one character time apart ---
    std::int64_t budget = cpuClocks;
    while (budget > 0)
    {
        if (! rxBusy_)
        {
            if (rxLine_.empty()) break;
            rxShift_ = rxLine_.front();
            rxLine_.pop_front();
            rxBusy_ = true;
            rxClock_ = charClocks;
        }
        const auto step = std::min (budget, rxClock_);
        rxClock_ -= step;
        budget -= step;
        if (rxClock_ <= 0)
        {
            rxBusy_ = false;
            if (command_ & 0x04)
            {
                if (rxReady_) overrun_ = true;
                rxBuffer_ = rxShift_;
                rxReady_ = true;
            }
        }
    }

    updateIrq();
}

// ===========================================================================
// V50
// ===========================================================================
V50::V50 (Bus& external)
    : ext_ (external), cpu_ (*this)
{
    tcu_.setEdgesObserved (1, false);     // TOUT1 only clocks the SCU (its rate is what counts)
    tcu_.setOutCallback ([this] (int ch, bool level)
    {
        if (ch == 0) icu_.setInput (0, level);
        else if (ch == 2) icu_.setInput (2, level);
    });
    scu_.setIrqCallback ([this] (bool level) { icu_.setInput (1, level); });
    reset();
}

void V50::reset()
{
    cfg_.fill (0);
    dmau_.fill (0);
    cfg_[0x0C] = 0x00;  // OPHA
    cfg_[0x0D] = 0x00;  // OPSEL: all peripherals disabled after reset
    icu_.reset();
    tcu_.reset();
    pendingTicks_ = 0;
    quietTicks_ = 0;
    scu_.reset();
    prescaleAcc_ = 0;
    cpu_.reset();
}

V50::Unit V50::decode (std::uint16_t port, int& reg) const noexcept
{
    if (port >= 0xFFF0) { reg = port & 15; return Unit::Config; }

    const std::uint8_t opsel = cfg_[0x0D];
    const auto base = [&] (int ula) { return std::uint16_t ((cfg_[0x0C] << 8) | cfg_[std::size_t (ula)]); };

    if ((opsel & 0x02) && (port & 0xFFFD) == base (0x0A)) { reg = (port >> 1) & 1; return Unit::Icu; }
    if ((opsel & 0x04) && (port & 0xFFF9) == base (0x09)) { reg = (port >> 1) & 3; return Unit::Tcu; }
    if ((opsel & 0x08) && (port & 0xFFF9) == base (0x08)) { reg = (port >> 1) & 3; return Unit::Scu; }
    if ((opsel & 0x01) && (port & 0xFFF0) == base (0x0B)) { reg = port & 15; return Unit::Dmau; }
    return Unit::None;
}

std::uint8_t V50::ioRead8 (std::uint16_t port)
{
    int reg = 0;
    switch (decode (port, reg))
    {
        case Unit::Config: return cfg_[std::size_t (reg)];
        case Unit::Icu:    return icu_.read (reg);
        case Unit::Tcu:    syncTimers(); return tcu_.read (reg);
        case Unit::Scu:    return scu_.read (reg);
        case Unit::Dmau:   return dmau_[std::size_t (reg)];
        default:           return ext_.ioRead8 (port);
    }
}

void V50::ioWrite8 (std::uint16_t port, std::uint8_t v)
{
    int reg = 0;
    switch (decode (port, reg))
    {
        case Unit::Config: cfg_[std::size_t (reg)] = v; break;
        case Unit::Icu:    icu_.write (reg, v); break;
        case Unit::Tcu:    syncTimers(); tcu_.write (reg, v); quietTicks_ = tcu_.quietClocks(); break;
        case Unit::Scu:    scu_.write (reg, v); break;
        case Unit::Dmau:   dmau_[std::size_t (reg)] = v; break;
        default:           ext_.ioWrite8 (port, v); break;
    }
}

std::uint16_t V50::ioRead16 (std::uint16_t port)
{
    int reg = 0;
    if (decode (port, reg) != Unit::None)
        return std::uint16_t (0xFF00 | ioRead8 (port));   // on-chip units are 8 bits wide
    return ext_.ioRead16 (port);
}

void V50::ioWrite16 (std::uint16_t port, std::uint16_t v)
{
    int reg = 0;
    if (decode (port, reg) != Unit::None) { ioWrite8 (port, std::uint8_t (v)); return; }
    ext_.ioWrite16 (port, v);
}

void V50::advancePeripherals (int cycles)
{
    const int pre = timerPrescaler();
    prescaleAcc_ += cycles;
    const int ticks = prescaleAcc_ / pre;
    prescaleAcc_ -= ticks * pre;
    // Timer clocks that change nothing visible are deferred; they are applied as soon as one
    // would trigger an event (in the same instruction as before) or the timers are accessed.
    pendingTicks_ += ticks;
    if (pendingTicks_ > quietTicks_) syncTimers();

    // SCU baud clock = TOUT1 (rate generator / square wave on counter 1).
    int bitClocks = 0;
    if (tcu_.mode (1) == 2 || tcu_.mode (1) == 3)
        bitClocks = int (pre * tcu_.reloadValue (1)) * scu_.baudFactor();
    scu_.advance (cycles, bitClocks);
}

std::int64_t V50::run (std::int64_t cycles)
{
    std::int64_t done = 0;
    while (done < cycles)
    {
        cpu_.setIntr (icu_.intPending());

        int c;
        if (cpu_.isHalted() && ! icu_.intPending())
            c = int (std::min<std::int64_t> (cycles - done, 16));  // idle: keep the timers running
        else
            c = cpu_.step();

        advancePeripherals (c);
        done += c;
    }
    return done;
}

} // namespace za0::cpu
