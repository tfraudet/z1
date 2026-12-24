// SPDX-License-Identifier: MIT
//
// Machine-level tests running the real firmware (skipped without the ROMs).
#include <array>
#include <cmath>
#include <cstdlib>
#include <catch2/catch_test_macros.hpp>

#include "machine/FactoryReset.h"
#include "machine/Hd44780.h"
#include "machine/M1Machine.h"
#include "machine/Panel.h"
#include "rom/RomSet.h"

#include <memory>

using namespace za0;
using namespace za0::machine;

// --- HD44780 (no ROM needed) -------------------------------------------------
TEST_CASE ("HD44780: 2-line addressing, entry mode and clear", "[lcd]")
{
    Hd44780 lcd;
    lcd.reset();
    lcd.write (false, 0x38);   // 8-bit, 2 lines
    lcd.write (false, 0x0C);   // display on
    lcd.write (false, 0x06);   // increment
    lcd.write (false, 0x80 | 0x26);
    for (char c : std::string ("ABC")) lcd.write (true, std::uint8_t (c));
    CHECK (lcd.charAt (0, 38) == 'A');
    CHECK (lcd.charAt (0, 39) == 'B');
    CHECK (lcd.charAt (1, 0) == 'C');      // wraps from 27 to 40
    CHECK (lcd.read (false) == 0x41);      // address counter, busy flag clear
    CHECK (lcd.displayOn());

    lcd.write (false, 0x40 | 8);           // CGRAM char 1, row 0
    lcd.write (true, 0x1F);
    CHECK (lcd.cgram()[8] == 0x1F);

    lcd.write (false, 0x01);
    CHECK (lcd.rowText (0) == std::string (40, ' '));
}

// --- firmware ----------------------------------------------------------------
namespace {
std::unique_ptr<FirmwareImage> loadFirmware()
{
    std::string error;
    auto fw = std::make_unique<FirmwareImage> (FirmwareImage::load (ZA0_ROM_DIR, kFirmwareRev19, error));
    if (! fw->isValid()) return nullptr;
    fw->applyBranding();
    return fw;
}

std::string row (const M1Machine& m, int r) { return m.lcd().rowText (r); }
} // namespace

TEST_CASE ("Cold boot shows the ZA0 banner, then PROG mode", "[machine][needs-rom]")
{
    auto fw = loadFirmware();
    if (! fw) SKIP ("ROM files not present");

    M1Machine m (*fw);
    runSeconds (m, 0.5);
    CHECK (row (m, 1).find ("Music Workstation  ZA0") != std::string::npos);
    CHECK (row (m, 1).find ("KORG") == std::string::npos);

    runSeconds (m, 3.0);
    CHECK (row (m, 0).rfind ("PROG  I00 Init Prog", 0) == 0);
    CHECK_FALSE (lcdContains (m, "Battery Low"));
    CHECK ((m.leds() >> LedProg) & 1);
    CHECK ((m.leds() >> LedInt) & 1);
}

TEST_CASE ("Panel switches navigate the modes", "[machine][needs-rom]")
{
    auto fw = loadFirmware();
    if (! fw) SKIP ("ROM files not present");

    M1Machine m (*fw);
    runSeconds (m, 3.0);

    pressSwitch (m, "up");
    CHECK (row (m, 0).rfind ("PROG  I01", 0) == 0);

    pressSwitch (m, "combi");
    CHECK (row (m, 0).rfind ("COMBI", 0) == 0);
    CHECK ((m.leds() >> LedCombi) & 1);

    pressSwitch (m, "edit-prog");
    CHECK (lcdContains (m, "OSC BASIC"));
    pressSwitch (m, "page+");
    CHECK (lcdContains (m, "OSC1"));

    pressSwitch (m, "global");
    CHECK (lcdContains (m, "Master Tune"));
    CHECK ((m.leds() >> LedGlobal) & 1);
}

TEST_CASE ("Keyboard and MIDI IN both play notes", "[machine][needs-rom]")
{
    auto fw = loadFirmware();
    if (! fw) SKIP ("ROM files not present");

    M1Machine m (*fw);
    std::vector<std::uint8_t> out;
    m.setMidiOut ([&] (std::uint8_t b) { if (b != 0xFE) out.push_back (b); });
    int soundWrites = 0;
    m.onSoundWrite = [&] (std::uint16_t, std::uint8_t) { ++soundWrites; };
    runSeconds (m, 3.0);
    out.clear();
    soundWrites = 0;

    // Local keyboard: the firmware echoes the note on MIDI OUT with the same velocity.
    m.keyboard().keyDown (60, 100);
    runSeconds (m, 0.1);
    m.keyboard().keyUp (60);
    runSeconds (m, 0.1);
    REQUIRE (out.size() >= 6);
    CHECK (out[0] == 0x90); CHECK (out[1] == 60); CHECK (out[2] == 100);
    CHECK (out[3] == 0x80); CHECK (out[4] == 60);
    CHECK (soundWrites > 20);

    // MIDI IN note on: voice allocation writes into the TG and VDF.
    soundWrites = 0;
    for (auto b : { 0x90, 0x40, 0x64 }) m.midiIn (std::uint8_t (b));
    runSeconds (m, 0.1);
    CHECK (soundWrites > 20);
}

TEST_CASE ("Sound registers: pitch is a linear increment, envelopes are refreshed while a note is held", "[machine][needs-rom]")
{
    auto fw = loadFirmware();
    if (! fw) SKIP ("ROM files not present");

    M1Machine m (*fw);
    std::array<std::uint8_t, 0x2000> last {};
    int ampWrites = 0, lastPitch = 0, lastAmpSlope = 0;
    m.onSoundWrite = [&] (std::uint16_t port, std::uint8_t v)
    {
        last[port & 0x1FFF] = v;
        if (port >= 0x440 && port < 0x480) ++ampWrites;          // VDF2 amplitude targets
        // TG pitch: 1004+8v (low), 1006+8v (high) - linear phase increment, 0x1000 = original rate.
        if (port >= 0x1000 && port < 0x1080 && (port & 7) == 6) lastPitch = last[port - 2] | (v << 8);
        // VDF2 amp slope: 0400+4v (low), 0402+4v (high).
        if (port >= 0x400 && port < 0x440 && (port & 3) == 2) lastAmpSlope = std::int16_t (last[port - 2] | (v << 8));
    };
    runSeconds (m, 3.0);

    auto pitch = [&] { return lastPitch; };
    m.keyboard().keyDown (60, 100);
    runSeconds (m, 0.05);
    const int p60 = pitch();
    m.keyboard().keyUp (60);
    runSeconds (m, 1.0);
    m.keyboard().keyDown (64, 100);      // same multisound zone as 60 on Init Prog
    runSeconds (m, 0.05);
    const int p64 = pitch();
    CHECK (p60 > 0);
    CHECK (std::abs (double (p64) / double (p60) - std::pow (2.0, 4.0 / 12.0)) < 0.002);

    // While the key is held, the firmware keeps the voice (TG status = key-on latch) and
    // refreshes the amplitude every ~21 ms.
    ampWrites = 0;
    runSeconds (m, 0.5);
    CHECK (ampWrites >= 2 * 20);
    m.keyboard().keyUp (64);
    runSeconds (m, 0.1);
    CHECK (lastAmpSlope < 0);                                                  // release
}

TEST_CASE ("Factory reset through the panel loads the preload", "[machine][needs-rom][slow]")
{
    auto fw = loadFirmware();
    if (! fw) SKIP ("ROM files not present");
    std::vector<std::uint8_t> syx;
    if (! readFile (ZA0_PRELOAD_SYX, syx)) SKIP ("preload not present");

    M1Machine m (*fw);
    std::string error;
    REQUIRE (factoryReset (m, syx, error));
    CHECK (error.empty());
    CHECK (row (m, 0).rfind ("PROG  I00 Universe", 0) == 0);

    pressSwitch (m, "combi");
    CHECK (row (m, 0).rfind ("COMBI I00 FilmScore", 0) == 0);

    // The data survives a power cycle (battery RAM); the firmware restarts in PROG mode.
    m.reset();
    runSeconds (m, 3.0);
    CHECK (row (m, 0).rfind ("PROG  I00 Universe", 0) == 0);
}

TEST_CASE ("ROM card: the firmware reads its programs and cannot write it", "[machine][needs-rom]")
{
    auto fw = loadFirmware();
    std::vector<std::uint8_t> card;
    if (! fw || ! readFile (ZA0_ROM_CARD, card)) SKIP ("ROM files or ROM card image not present");
    REQUIRE (card.size() == M1Machine::kCardSize);

    M1Machine m (*fw);
    m.insertCard (card, false);
    runSeconds (m, 3.0);
    pressSwitch (m, "card");
    runSeconds (m, 0.5);
    INFO (row (m, 0) << " | " << row (m, 1));
    CHECK (row (m, 0).rfind ("PROG  C00", 0) == 0);
    CHECK (m.card() == card);
    CHECK (! m.cardWritable());
    CHECK (! m.cardModified());
}

TEST_CASE ("RAM card: reading programs does not modify the card", "[machine][needs-rom]")
{
    // The plugin rewrites a RAM card file only when the firmware has changed it.
    auto fw = loadFirmware();
    std::vector<std::uint8_t> card;
    if (! fw || ! readFile (ZA0_ROM_CARD, card)) SKIP ("ROM files or card image not present");

    M1Machine m (*fw);
    m.insertCard (card, true);
    runSeconds (m, 3.0);
    pressSwitch (m, "card");
    for (int i = 0; i < 5; ++i) pressSwitch (m, "up");
    runSeconds (m, 0.5);
    INFO (row (m, 0));
    CHECK (row (m, 0).rfind ("PROG  C05", 0) == 0);
    CHECK (m.cardWritable());
    CHECK (! m.cardModified());
    CHECK (m.card() == card);
}
