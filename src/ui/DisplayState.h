// SPDX-License-Identifier: MIT
#pragma once

#include <array>
#include <cstdint>

/// Snapshot of the front panel outputs, published by the audio thread.
struct Za0DisplayState
{
    std::array<std::uint8_t, 80> chars {};       ///< 2 rows x 40 character codes
    std::array<std::uint8_t, 64> cgram {};       ///< user glyphs 0-7, 8 rows of 5 bits
    std::uint16_t leds = 0;
    bool displayOn = false;
    bool cursorOn = false, blinkOn = false;
    std::int8_t cursorRow = -1, cursorColumn = -1;   ///< -1 = not visible
};
