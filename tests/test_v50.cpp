// SPDX-License-Identifier: MIT
#include <algorithm>
#include <catch2/catch_test_macros.hpp>

#include "cpu/V50.h"

#include <vector>

using namespace za0::cpu;

// ---------------------------------------------------------------------------
TEST_CASE ("ICU: init sequence, priority, EOI", "[v50][icu]")
{
    Icu8259 icu;
    icu.reset();
    icu.write (0, 0x1B);    // ICW1: level triggered, single, ICW4 needed (as in the firmware)
    icu.write (1, 0x08);    // ICW2: vector base 8
    icu.write (1, 0x01);    // ICW4
    icu.write (1, 0xF0);    // OCW1: IR0-3 enabled

    CHECK_FALSE (icu.intPending());

    icu.setInput (2, true);
    icu.setInput (1, true);
    REQUIRE (icu.intPending());
    CHECK (icu.acknowledge() == 0x09);      // IR1 has priority over IR2
    CHECK_FALSE (icu.intPending());          // IR2 blocked by IR1 in service

    icu.setInput (1, false);
    icu.write (0, 0x20);                     // non-specific EOI
    REQUIRE (icu.intPending());
    CHECK (icu.acknowledge() == 0x0A);

    icu.setInput (2, false);
    icu.write (0, 0x20);
    CHECK_FALSE (icu.intPending());

    icu.setInput (5, true);                  // masked
    CHECK_FALSE (icu.intPending());
}

TEST_CASE ("ICU: edge triggered requests are latched", "[v50][icu]")
{
    Icu8259 icu;
    icu.reset();
    icu.write (0, 0x13);    // edge, single, ICW4
    icu.write (1, 0x20);
    icu.write (1, 0x01);
    icu.write (1, 0x00);

    icu.setInput (3, true);
    icu.setInput (3, false);                 // pulse
    REQUIRE (icu.intPending());
    CHECK (icu.acknowledge() == 0x23);
    icu.write (0, 0x20);
    CHECK_FALSE (icu.intPending());
}

// ---------------------------------------------------------------------------
TEST_CASE ("TCU mode 0: OUT rises after N+1 clocks and stays high", "[v50][tcu]")
{
    Tcu8254 tcu;
    tcu.reset();
    tcu.write (3, 0x30);    // counter 0, LSB+MSB, mode 0
    CHECK_FALSE (tcu.out (0));
    tcu.write (0, 10);
    tcu.write (0, 0);

    tcu.tick (10);
    CHECK_FALSE (tcu.out (0));
    tcu.tick (1);
    CHECK (tcu.out (0));
    tcu.tick (100);
    CHECK (tcu.out (0));

    // Reloading drops OUT again
    tcu.write (3, 0x30);
    tcu.write (0, 2);
    tcu.write (0, 0);
    CHECK_FALSE (tcu.out (0));
    tcu.tick (3);
    CHECK (tcu.out (0));
}

TEST_CASE ("TCU mode 3: square wave period", "[v50][tcu]")
{
    Tcu8254 tcu;
    tcu.reset();
    tcu.write (3, 0x76);    // counter 1, LSB+MSB, mode 3 (as in the firmware)
    tcu.write (1, 4);
    tcu.write (1, 0);

    int edges = 0;
    bool last = tcu.out (1);
    tcu.tick (1);                            // load
    for (int i = 0; i < 400; ++i)
    {
        tcu.tick (1);
        if (tcu.out (1) != last) { ++edges; last = tcu.out (1); }
    }
    CHECK (edges == 200);                    // period 4 clocks = 2 edges per 4 clocks
    CHECK (tcu.reloadValue (1) == 4);
}

TEST_CASE ("TCU: bulk ticks match clock-by-clock counting", "[v50][tcu]")
{
    // Every mode, binary and BCD, small and wrapping counts, reprogrammed while counting;
    // compares OUT edges (time and level) and the counter values.
    struct Setup { std::uint8_t control; std::uint16_t count; };
    const Setup setups[] = {
        { 0x30, 5 }, { 0x30, 0 }, { 0x34, 3 }, { 0x34, 2 }, { 0x36, 7 }, { 0x36, 4 }, { 0x36, 1 },
        { 0x38, 9 }, { 0x31, 0x0012 }, { 0x35, 0x0100 }, { 0x37, 0x0009 }, { 0x34, 0 }, { 0x36, 0 },
    };
    for (const auto& s : setups)
        for (const int chunk : { 1, 3, 7, 64, 1000 })
        {
            Tcu8254 bulk, exact;
            std::vector<std::pair<int, int>> edgesBulk, edgesExact;   // (clock, channel * 2 + level)
            int clock = 0;
            bulk.setOutCallback ([&] (int ch, bool v) { edgesBulk.push_back ({ clock, ch * 2 + v }); });
            exact.setOutCallback ([&] (int ch, bool v) { edgesExact.push_back ({ clock, ch * 2 + v }); });
            for (auto* t : { &bulk, &exact })
            {
                t->reset();
                for (int ch = 0; ch < 3; ++ch)
                {
                    t->write (3, std::uint8_t ((ch << 6) | s.control));
                    t->write (ch, std::uint8_t (s.count + ch));
                    t->write (ch, std::uint8_t ((s.count + ch) >> 8));
                }
            }
            edgesBulk.clear(); edgesExact.clear();
            for (int n = 0; n < 150000; n += chunk)
            {
                clock = n;
                bulk.tick (chunk);
                exact.tickExact (chunk);
                if (n == 70000)          // reload while counting
                    for (auto* t : { &bulk, &exact }) { t->write (1, 3); t->write (1, 0); }
                for (int ch = 0; ch < 3; ++ch)
                {
                    bulk.write (3, std::uint8_t (ch << 6));    // latch
                    exact.write (3, std::uint8_t (ch << 6));
                    const int b = bulk.read (ch) | (bulk.read (ch) << 8);
                    const int e = exact.read (ch) | (exact.read (ch) << 8);
                    REQUIRE (b == e);
                }
            }
            // Within one call the channels are advanced one after the other: same edges per call,
            // in a different order (the CPU only sees the state between calls).
            std::sort (edgesBulk.begin(), edgesBulk.end());
            std::sort (edgesExact.begin(), edgesExact.end());
            INFO ("control " << int (s.control) << " count " << s.count << " chunk " << chunk);
            CHECK (edgesBulk == edgesExact);
        }
}

TEST_CASE ("TCU: unobserved periodic counters skip ahead to the same state", "[v50][tcu]")
{
    // Modes 2 and 3, even and odd counts, wrapping (0 = 65536), reprogrammed while counting.
    const std::uint8_t controls[] = { 0x34, 0x36 };
    const std::uint16_t counts[] = { 2, 3, 4, 5, 8, 9, 13, 100, 0 };
    for (const auto control : controls)
        for (const auto count : counts)
            for (const int chunk : { 1, 2, 5, 333, 4096 })
            {
                Tcu8254 bulk, exact;
                for (int ch = 0; ch < 3; ++ch) bulk.setEdgesObserved (ch, false);
                for (auto* t : { &bulk, &exact })
                {
                    t->reset();
                    for (int ch = 0; ch < 3; ++ch)
                    {
                        t->write (3, std::uint8_t ((ch << 6) | control));
                        t->write (ch, std::uint8_t (count + 2 * ch));
                        t->write (ch, std::uint8_t ((count + 2 * ch) >> 8));
                    }
                }
                INFO ("control " << int (control) << " count " << count << " chunk " << chunk);
                for (int n = 0; n < 300000; n += chunk)
                {
                    bulk.tick (chunk);
                    exact.tickExact (chunk);
                    if (n == 100000)
                        for (auto* t : { &bulk, &exact }) { t->write (2, 7); t->write (2, 0); }
                    for (int ch = 0; ch < 3; ++ch)
                    {
                        REQUIRE (bulk.out (ch) == exact.out (ch));
                        bulk.write (3, std::uint8_t (0xC0 | (2 << ch) | 0x10));     // read-back: latch count
                        exact.write (3, std::uint8_t (0xC0 | (2 << ch) | 0x10));
                        const int b = bulk.read (ch) | (bulk.read (ch) << 8);
                        const int e = exact.read (ch) | (exact.read (ch) << 8);
                        REQUIRE (b == e);
                    }
                }
            }
}

TEST_CASE ("TCU: counter latch and read-back", "[v50][tcu]")
{
    Tcu8254 tcu;
    tcu.reset();
    tcu.write (3, 0xB0);    // counter 2, LSB+MSB, mode 0
    tcu.write (2, 0x28);
    tcu.write (2, 0x0A);    // 0x0A28 = 2600
    tcu.tick (101);         // load + 100
    tcu.write (3, 0x80);    // latch counter 2
    tcu.tick (5);
    const int lo = tcu.read (2);
    const int hi = tcu.read (2);
    CHECK ((lo | (hi << 8)) == 2500);

    tcu.write (3, 0xE8);    // read-back: status of counter 2
    const auto st = tcu.read (2);
    CHECK ((st & 0x0E) == 0);               // mode 0
    CHECK ((st & 0x30) == 0x30);            // LSB+MSB
    CHECK_FALSE (st & 0x80);                // OUT low
}

TEST_CASE ("TCU: BCD counting", "[v50][tcu]")
{
    Tcu8254 tcu;
    tcu.reset();
    tcu.write (3, 0x31);    // counter 0, mode 0, BCD
    tcu.write (0, 0x00);
    tcu.write (0, 0x01);    // 0100 BCD = 100
    tcu.tick (100);
    CHECK_FALSE (tcu.out (0));
    tcu.tick (1);
    CHECK (tcu.out (0));
}

// ---------------------------------------------------------------------------
TEST_CASE ("SCU: MIDI framing at the programmed baud rate", "[v50][scu]")
{
    Scu scu;
    std::vector<std::uint8_t> sent;
    bool irq = false;
    scu.setTxCallback ([&] (std::uint8_t b) { sent.push_back (b); });
    scu.setIrqCallback ([&] (bool l) { irq = l; });
    scu.reset();

    scu.write (2, 0x4E);    // async, 8N1, x16
    scu.write (1, 0x35);    // TxEN, RxE, error reset, RTS
    scu.write (3, 0x02);    // receive interrupt enabled, transmit masked
    CHECK (scu.bitsPerCharacter() == 10);
    CHECK (scu.baudFactor() == 16);

    const int bitClocks = 4 * 4 * 16;        // 8 MHz / 4 (prescaler) / 4 (TOUT1) / 16 = 31250 baud
    scu.receive (0x90);
    scu.receive (0x3C);

    scu.advance (2559, bitClocks);
    CHECK_FALSE (scu.read (1) & 0x02);
    scu.advance (1, bitClocks);
    CHECK (scu.read (1) & 0x02);             // RxRDY after exactly one character (320 µs)
    CHECK (irq);
    CHECK (scu.read (0) == 0x90);
    CHECK_FALSE (irq);

    scu.advance (2560, bitClocks);
    CHECK (scu.read (0) == 0x3C);

    // Transmit
    scu.write (0, 0xF8);
    scu.write (0, 0xFE);
    CHECK_FALSE (scu.read (1) & 0x01);       // buffer full
    scu.advance (2560, bitClocks);
    REQUIRE (sent.size() == 1);
    CHECK (sent[0] == 0xF8);
    CHECK (scu.read (1) & 0x01);
    scu.advance (2560, bitClocks);
    REQUIRE (sent.size() == 2);
    CHECK (sent[1] == 0xFE);
}

TEST_CASE ("SCU: overrun is flagged when the buffer is not read", "[v50][scu]")
{
    Scu scu;
    scu.reset();
    scu.write (2, 0x4E);
    scu.write (1, 0x04);
    scu.receive (1);
    scu.receive (2);
    scu.advance (5120, 256);
    CHECK (scu.read (1) & 0x10);
    CHECK (scu.read (0) == 2);
    scu.write (1, 0x14);                     // error reset
    CHECK_FALSE (scu.read (1) & 0x10);
}

// ---------------------------------------------------------------------------
namespace {
struct RamBus final : Bus
{
    std::vector<std::uint8_t> mem = std::vector<std::uint8_t> (1 << 20, 0xF4);   // HLT everywhere
    std::uint8_t memRead8 (std::uint32_t a) override { return mem[a & 0xFFFFF]; }
    void memWrite8 (std::uint32_t a, std::uint8_t v) override { mem[a & 0xFFFFF] = v; }
    std::uint8_t ioRead8 (std::uint16_t) override { return 0xFF; }
    void ioWrite8 (std::uint16_t, std::uint8_t) override {}

    void put (std::uint32_t a, std::initializer_list<std::uint8_t> bytes)
    {
        for (auto b : bytes) mem[a++] = b;
    }
};
} // namespace

TEST_CASE ("V50: firmware-style setup, timer 0 interrupt wakes the CPU from HLT", "[v50]")
{
    RamBus bus;
    V50 v50 (bus);

    // Reset vector -> 0000:0100
    bus.put (0xFFFF0, { 0xEA, 0x00, 0x01, 0x00, 0x00 });
    // IVT: vector 8 (IR0) -> 0000:0200
    bus.put (0x20, { 0x00, 0x02, 0x00, 0x00 });

    bus.put (0x100, {
        0xBC, 0x00, 0x80,               // mov sp, 8000h
        0xBA, 0xFD, 0xFF,               // mov dx, FFFDh
        0xB0, 0x0E, 0xEE,               // OPSEL = ICU|TCU|SCU
        0xBA, 0xF9, 0xFF, 0xB0, 0x08, 0xEE,   // TULA = 08
        0xBA, 0xF8, 0xFF, 0xB0, 0x10, 0xEE,   // SULA = 10
        0xBA, 0xF0, 0xFF, 0xB0, 0x01, 0xEE,   // TCKS = 01 (prescaler /4)
        0xB0, 0x1B, 0xE6, 0x00,         // ICW1
        0xB0, 0x08, 0xE6, 0x02,         // ICW2
        0xB0, 0x01, 0xE6, 0x02,         // ICW4
        0xB0, 0xFE, 0xE6, 0x02,         // IMR: IR0 only
        0xB0, 0x30, 0xE6, 0x0E,         // counter 0 mode 0
        0xB0, 0x64, 0xE6, 0x08,         // count = 100
        0xB0, 0x00, 0xE6, 0x08,
        0xFB,                           // sti
        0xF4,                           // hlt
        0xEB, 0xFE,                     // jmp $
    });
    // ISR: inc byte [0500h]; reload timer (OUT low); EOI; iret
    bus.put (0x200, {
        0xFE, 0x06, 0x00, 0x05,
        0xB0, 0x30, 0xE6, 0x0E,
        0xB0, 0x64, 0xE6, 0x08,
        0xB0, 0x00, 0xE6, 0x08,
        0xB0, 0x20, 0xE6, 0x00,
        0xCF,
    });
    bus.mem[0x500] = 0;

    v50.reset();
    v50.run (2000);
    CHECK (v50.timerPrescaler() == 4);
    CHECK (v50.configRegister (0xFFFD) == 0x0E);

    // 101 timer clocks x 4 = 404 CPU clocks per period: about 24 interrupts in 10000 clocks.
    v50.run (10000);
    const int count = bus.mem[0x500];
    CHECK (count >= 20);
    CHECK (count <= 26);
}
