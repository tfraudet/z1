// SPDX-License-Identifier: MIT
#pragma once

#include <cstdint>
#include <functional>
#include <string>

namespace z1::cpu {

/// One disassembled V30 instruction (Intel syntax, NEC extensions with NEC mnemonics).
struct DisasmLine
{
    std::string text;
    int length = 0;

    // Static control-flow information, used by tracing and RE tools.
    bool isBranch = false;      ///< any jump/call/ret/int
    bool hasTarget = false;     ///< direct near or far target known
    bool isCall = false;
    bool isFar = false;
    std::uint16_t targetSeg = 0, targetOff = 0;
};

/// `read` returns the byte at a physical address. Decoding starts at cs:ip.
DisasmLine disassemble (const std::function<std::uint8_t (std::uint32_t)>& read, std::uint16_t cs, std::uint16_t ip);

} // namespace z1::cpu
