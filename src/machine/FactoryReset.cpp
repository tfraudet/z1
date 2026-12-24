// SPDX-License-Identifier: MIT
#include "FactoryReset.h"

#include "Panel.h"

namespace za0::machine {

void runSeconds (M1Machine& m, double seconds)
{
    auto clocks = std::int64_t (seconds * M1Machine::kCpuClock);
    while (clocks > 0) clocks -= m.run (clocks);
}

bool pressSwitch (M1Machine& m, const std::string& name, double holdSeconds, double afterSeconds)
{
    const int code = switchCode (name);
    if (code < 0) return false;
    m.setSwitch (code, true);
    runSeconds (m, holdSeconds);
    m.setSwitch (code, false);
    runSeconds (m, afterSeconds);
    return true;
}

bool lcdContains (const M1Machine& m, const std::string& text)
{
    for (int r = 0; r < Hd44780::kRows; ++r)
        if (m.lcd().rowText (r).find (text) != std::string::npos) return true;
    return false;
}

namespace {
bool pageUntil (M1Machine& m, const std::string& title)
{
    for (int i = 0; i < 40 && ! lcdContains (m, title); ++i)
        pressSwitch (m, "page+");
    return lcdContains (m, title);
}
} // namespace

bool factoryReset (M1Machine& m, const std::vector<std::uint8_t>& sysex, std::string& error)
{
    if (sysex.size() < 8 || sysex[0] != 0xF0 || sysex.back() != 0xF7)
    { error = "invalid SysEx file"; return false; }

    m.clearRam();
    m.reset();
    runSeconds (m, 3.0);      // boot banner, then the firmware ignores switches for ~2 s

    pressSwitch (m, "global");
    if (! pageUntil (m, "MIDI FILTERING")) { error = "GLOBAL MIDI FILTERING page not found"; return false; }
    if (! lcdContains (m, "EXCL:ENA"))
    {
        pressSwitch (m, "h");
        pressSwitch (m, "up");
        if (! lcdContains (m, "EXCL:ENA")) { error = "cannot enable exclusive reception"; return false; }
    }
    if (! pageUntil (m, "MIDI DATA DUMP")) { error = "GLOBAL MIDI DATA DUMP page not found"; return false; }

    for (auto b : sysex) m.midiIn (b);

    // 31 250 baud = 3125 bytes/s, plus processing time.
    const double transfer = double (sysex.size()) / 3125.0;
    runSeconds (m, transfer);
    for (int i = 0; i < 100 && ! lcdContains (m, "Completed"); ++i) runSeconds (m, 0.1);
    if (! lcdContains (m, "Completed")) { error = "the firmware did not accept the dump"; return false; }

    m.reset();                // power cycle, the battery RAM keeps the data
    runSeconds (m, 3.0);
    return true;
}

} // namespace za0::machine
