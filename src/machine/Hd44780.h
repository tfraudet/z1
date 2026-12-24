// SPDX-License-Identifier: MIT
//
// HD44780-compatible character LCD controller, 8-bit interface, 2 lines x 40.
#pragma once

#include <array>
#include <cstdint>
#include <string>

namespace za0::machine {

class Hd44780
{
public:
    static constexpr int kColumns = 40;
    static constexpr int kRows = 2;

    void reset();

    /// Bus cycle: RS selects data (true) or instruction register (false).
    void write (bool rs, std::uint8_t value);
    std::uint8_t read (bool rs);

    // --- display state ---
    bool displayOn() const noexcept { return displayOn_; }
    bool cursorOn() const noexcept { return cursorOn_; }
    bool blinkOn() const noexcept { return blinkOn_; }
    int cursorAddress() const noexcept { return ac_; }
    /// Visible position of the cursor (row, column), or false if it is in CGRAM or off-screen.
    bool cursorPosition (int& row, int& column) const noexcept
    {
        if (acInCgram_ || (ac_ & 0x3F) >= 40) return false;
        row = (ac_ & 0x40) ? 1 : 0;
        column = ((ac_ & 0x3F) - shift_ + 40) % 40;
        return true;
    }

    /// Character code shown at (row, column), after display shift.
    std::uint8_t charAt (int row, int column) const noexcept;
    /// 5x8 user-defined glyph rows (CGRAM), char 0-7 (codes 08-0F mirror 00-07).
    const std::array<std::uint8_t, 64>& cgram() const noexcept { return cgram_; }

    /// Text of a row, with non-ASCII codes replaced (CGRAM -> '#', others -> '?').
    std::string rowText (int row) const;

    /// Incremented on every change of the visible content.
    std::uint32_t revision() const noexcept { return revision_; }

private:
    int ddramIndex (int address) const noexcept;   // DDRAM address -> storage index (0-79), -1 if invalid
    void moveCursor();

    std::array<std::uint8_t, 80> ddram_ {};
    std::array<std::uint8_t, 64> cgram_ {};
    int ac_ = 0;
    bool acInCgram_ = false;
    bool increment_ = true, shiftOnWrite_ = false;
    bool displayOn_ = false, cursorOn_ = false, blinkOn_ = false;
    bool twoLines_ = true;
    int shift_ = 0;
    std::uint32_t revision_ = 0;
};

} // namespace za0::machine
