// SPDX-License-Identifier: MIT
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace za0 {

/// The sound ROMs of the main board, supplied by the user at runtime (never embedded):
/// - eight 4 Mbit PCM mask ROMs, 2 M words of 16-bit signed samples. IC36-IC39 hold the
///   low bytes and IC40-IC43 the high bytes of four consecutive 512 K-word blocks;
/// - the 512 Kbit DSP mask ROM, whose upper 32 KiB holds the VDF coefficient tables
///   (see doc/re/tg-registers.md, "ROM de masque"). IC20, IC26 and IC30 hold the same
///   data: any of ic20.bin, ic26.bin or ic30.bin is accepted.
class PcmRom
{
public:
    static constexpr std::size_t kWords = 0x200000;    ///< 2 M words (two banks of 1 M)
    static constexpr std::size_t kMaskRomSize = 0x10000;

    /// Loads and verifies the set from `directory`, or from its "korgm1p1" subfolder
    /// (MAME layout). On failure returns an invalid set and fills `error`.
    static PcmRom load (const std::string& directory, std::string& error);

    /// Builds a set from raw data (tests). `words` must hold kWords samples.
    static PcmRom fromData (std::vector<std::int16_t> words, std::vector<std::uint8_t> maskRom);

    bool isValid() const noexcept { return words_.size() == kWords && maskRom_.size() == kMaskRomSize; }
    const std::vector<std::int16_t>& words() const noexcept { return words_; }
    const std::vector<std::uint8_t>& maskRom() const noexcept { return maskRom_; }

private:
    std::vector<std::int16_t> words_;
    std::vector<std::uint8_t> maskRom_;
};

} // namespace za0
