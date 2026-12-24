// SPDX-License-Identifier: MIT
#include "Hd44780.h"

namespace za0::machine {

void Hd44780::reset()
{
    ddram_.fill (0x20);
    cgram_.fill (0);
    ac_ = 0;
    acInCgram_ = false;
    increment_ = true;
    shiftOnWrite_ = false;
    displayOn_ = cursorOn_ = blinkOn_ = false;
    twoLines_ = true;
    shift_ = 0;
    ++revision_;
}

int Hd44780::ddramIndex (int a) const noexcept
{
    if (! twoLines_) return a < 80 ? a : -1;
    if (a < 0x28) return a;
    if (a >= 0x40 && a < 0x68) return a - 0x40 + 40;
    return -1;
}

void Hd44780::moveCursor()
{
    if (acInCgram_)
    {
        ac_ = (ac_ + (increment_ ? 1 : -1)) & 0x3F;
        return;
    }
    if (twoLines_)
    {
        // 00-27 and 40-67, wrapping from one line to the other.
        if (increment_) ac_ = (ac_ == 0x27) ? 0x40 : (ac_ == 0x67 ? 0x00 : ac_ + 1);
        else            ac_ = (ac_ == 0x40) ? 0x27 : (ac_ == 0x00 ? 0x67 : ac_ - 1);
    }
    else
        ac_ = (ac_ + (increment_ ? 1 : 79)) % 80;
}

void Hd44780::write (bool rs, std::uint8_t v)
{
    if (rs)
    {
        if (acInCgram_) cgram_[std::size_t (ac_ & 0x3F)] = v & 0x1F;
        else if (const int i = ddramIndex (ac_); i >= 0) ddram_[std::size_t (i)] = v;
        moveCursor();
        if (shiftOnWrite_ && ! acInCgram_) shift_ = (shift_ + (increment_ ? 1 : -1) + 40) % 40;
        ++revision_;
        return;
    }

    if (v & 0x80)      { ac_ = v & 0x7F; acInCgram_ = false; }
    else if (v & 0x40) { ac_ = v & 0x3F; acInCgram_ = true; }
    else if (v & 0x20) { twoLines_ = (v & 0x08) != 0; }
    else if (v & 0x10)
    {
        const bool display = (v & 0x08) != 0, right = (v & 0x04) != 0;
        if (display) shift_ = (shift_ + (right ? -1 : 1) + 40) % 40;
        else { const bool inc = increment_; increment_ = right; moveCursor(); increment_ = inc; }
    }
    else if (v & 0x08) { displayOn_ = (v & 4) != 0; cursorOn_ = (v & 2) != 0; blinkOn_ = (v & 1) != 0; }
    else if (v & 0x04) { increment_ = (v & 2) != 0; shiftOnWrite_ = (v & 1) != 0; }
    else if (v & 0x02) { ac_ = 0; acInCgram_ = false; shift_ = 0; }
    else if (v & 0x01) { ddram_.fill (0x20); ac_ = 0; acInCgram_ = false; increment_ = true; shift_ = 0; }
    ++revision_;
}

std::uint8_t Hd44780::read (bool rs)
{
    if (! rs) return std::uint8_t (ac_ & 0x7F);    // busy flag is never set: instructions complete instantly
    std::uint8_t v = 0;
    if (acInCgram_) v = cgram_[std::size_t (ac_ & 0x3F)];
    else if (const int i = ddramIndex (ac_); i >= 0) v = ddram_[std::size_t (i)];
    moveCursor();
    return v;
}

std::uint8_t Hd44780::charAt (int row, int column) const noexcept
{
    const int c = (column + shift_) % 40;
    return ddram_[std::size_t (row * 40 + c)];
}

std::string Hd44780::rowText (int row) const
{
    std::string s;
    for (int c = 0; c < kColumns; ++c)
    {
        const auto ch = charAt (row, c);
        s += ch < 16 ? '#' : (ch >= 0x20 && ch < 0x7F ? char (ch) : '?');   // 00-0F = CGRAM (08-0F mirror 00-07)
    }
    return s;
}

} // namespace za0::machine
