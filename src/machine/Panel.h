// SPDX-License-Identifier: MIT
//
// Front panel switches and their position in the switch matrix
// (code = column * 8 + row; column = PA0-2, row = PB0-5). Codes come from the
// firmware's switch table (F75C:0A2E, 3 bytes per code) and were confirmed by
// pressing each position in the emulator. Codes 00, 01, 08, 09, 1C, 1D, 25 and
// 2D are unused (handler 0896 = no-op).
//
// LEDs (M1Machine::leds() bits): 0 INT, 1 COMBI, 2 PROG, 3 SEQ, 6 EDIT COMBI,
// 7 EDIT PROG, 8 GLOBAL, 11 BANK HOLD, 12 COMPARE, 13 REC.
#pragma once

#include <cstring>
#include <string>

namespace za0::machine {

struct PanelSwitch
{
    const char* name;
    int code;
};

inline constexpr PanelSwitch kPanelSwitches[] = {
    { "int", 0x02 }, { "card", 0x03 },
    { "combi", 0x04 }, { "edit-combi", 0x05 }, { "prog", 0x0A }, { "edit-prog", 0x0B }, { "seq", 0x0C }, { "global", 0x0D },
    { "up", 0x10 }, { "down", 0x11 },
    { "a", 0x12 }, { "b", 0x13 }, { "c", 0x14 }, { "d", 0x15 }, { "e", 0x30 }, { "f", 0x31 }, { "g", 0x32 }, { "h", 0x33 },
    { "page-", 0x34 }, { "page+", 0x35 },
    { "0", 0x20 }, { "1", 0x21 }, { "2", 0x22 }, { "3", 0x23 }, { "4", 0x24 },
    { "5", 0x28 }, { "6", 0x29 }, { "7", 0x2A }, { "8", 0x2B }, { "9", 0x2C },
    { "bank-hold", 0x18 }, { "compare", 0x19 }, { "rec", 0x1A }, { "start-stop", 0x1B },
};

enum Led { LedInt = 0, LedCombi = 1, LedProg = 2, LedSeq = 3, LedEditCombi = 6, LedEditProg = 7,
           LedGlobal = 8, LedBankHold = 11, LedCompare = 12, LedRec = 13 };

/// Matrix code of a switch by name (case-sensitive), -1 if unknown.
inline int switchCode (const std::string& name)
{
    for (const auto& s : kPanelSwitches)
        if (name == s.name) return s.code;
    return -1;
}

} // namespace za0::machine
