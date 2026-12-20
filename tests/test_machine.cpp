// SPDX-License-Identifier: MIT
//
// Machine-level tests running the real firmware (skipped without the ROMs).
#include <catch2/catch_test_macros.hpp>

#include "machine/FactoryReset.h"
#include "machine/Hd44780.h"
#include "machine/M1Machine.h"
#include "machine/Panel.h"
#include "rom/RomSet.h"

#include <memory>

using namespace z1;
using namespace z1::machine;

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
    auto fw = std::make_unique<FirmwareImage> (FirmwareImage::load (Z1_ROM_DIR, kFirmwareRev19, error));
    if (! fw->isValid()) return nullptr;
    fw->applyBranding();
    return fw;
}

std::string row (const M1Machine& m, int r) { return m.lcd().rowText (r); }
} // namespace

TEST_CASE ("Cold boot shows the Z1 banner, then PROG mode", "[machine][needs-rom]")
{
    auto fw = loadFirmware();
    if (! fw) SKIP ("ROM files not present");

    M1Machine m (*fw);
    runSeconds (m, 0.5);
    CHECK (row (m, 1).find ("Music Workstation  Z1") != std::string::npos);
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

TEST_CASE ("Factory reset through the panel loads the preload", "[machine][needs-rom][slow]")
{
    auto fw = loadFirmware();
    if (! fw) SKIP ("ROM files not present");
    std::vector<std::uint8_t> syx;
    if (! readFile (Z1_PRELOAD_SYX, syx)) SKIP ("preload not present");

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
