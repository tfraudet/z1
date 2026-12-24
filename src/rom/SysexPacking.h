// SPDX-License-Identifier: MIT
#pragma once

#include <cstdint>
#include <vector>

namespace za0::sysex {

/// 8-bit to 7-bit packing used by the instrument's SysEx dumps (owner's manual, MIDI data format).
/// Each group of up to 7 raw bytes becomes one prefix byte holding the high bits
/// (bit n = high bit of raw byte n) followed by the low 7 bits of each raw byte.
/// The last group may be partial. Banks are packed as one continuous stream.
std::vector<std::uint8_t> pack (const std::vector<std::uint8_t>& raw);

/// Inverse of pack(). Returns false if a payload byte has bit 7 set.
bool unpack (const std::vector<std::uint8_t>& packed, std::vector<std::uint8_t>& raw);

constexpr std::size_t packedSize (std::size_t rawSize) { return rawSize + (rawSize + 6) / 7; }

} // namespace za0::sysex
