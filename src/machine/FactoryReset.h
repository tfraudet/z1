// SPDX-License-Identifier: MIT
//
// Helpers that drive the emulated front panel like a user would.
#pragma once

#include "M1Machine.h"

#include <cstdint>
#include <string>
#include <vector>

namespace za0::machine {

/// Runs the machine for `seconds` of emulated time.
void runSeconds (M1Machine& m, double seconds);

/// Presses and releases a panel switch (by name, see Panel.h), then lets the firmware react.
bool pressSwitch (M1Machine& m, const std::string& name, double holdSeconds = 0.05, double afterSeconds = 0.25);

/// True if `text` appears on either LCD row.
bool lcdContains (const M1Machine& m, const std::string& text);

/// Factory reset, as described in the preload's instructions:
///  1. clear the battery RAM and power on (cold start);
///  2. GLOBAL mode, MIDI FILTERING page: enable exclusive reception;
///  3. MIDI DATA DUMP page, send the ALL DATA dump on MIDI IN and wait for "Completed";
///  4. power cycle.
/// The firmware parses the dump itself (H19). Returns false and fills `error` on failure.
bool factoryReset (M1Machine& m, const std::vector<std::uint8_t>& allDataSysex, std::string& error);

} // namespace za0::machine
