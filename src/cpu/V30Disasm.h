// SPDX-License-Identifier: MIT
#pragma once

#include <cstdint>
#include <functional>
#include <string>

namespace za0::cpu {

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
    bool isReturn = false;      ///< ret/retf/iret
    bool isUncondJump = false;  ///< jmp (any form): execution does not fall through
    bool isIndirect = false;    ///< call/jmp through register or memory

    // Operand information, used for cross-references.
    bool hasAbsMem = false;     ///< memory operand with a direct 16-bit offset ([1234h])
    std::uint16_t absOff = 0;
    int memSeg = -1;            ///< segment of the memory operand (0 ES, 1 CS, 2 SS, 3 DS), -1 if none
    int ioPort = -1;            ///< immediate port of IN/OUT
    bool ioUsesDx = false;      ///< IN/OUT through DX
    bool ioWrite = false;
    bool loadsDxImm = false;    ///< mov dx, imm16
    std::uint16_t imm = 0;
};

/// `read` returns the byte at a physical address. Decoding starts at cs:ip.
DisasmLine disassemble (const std::function<std::uint8_t (std::uint32_t)>& read, std::uint16_t cs, std::uint16_t ip);

} // namespace za0::cpu
