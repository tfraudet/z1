// SPDX-License-Identifier: MIT
//
// Static analysis of the firmware: recursive-descent disassembly seeded with
// dynamic information (coverage, interrupt and indirect-call targets), cross
// references and a symbol table.
#pragma once

#include "cpu/V30Disasm.h"
#include "rom/RomSet.h"

#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace za0::tools {

/// Data segment used by the firmware for its RAM variables (F75C:xxxx wraps into 00000-0FFFF).
constexpr std::uint16_t kFirmwareDs = 0xF75C;

/// Symbol table loaded from doc/re/symbols.txt.
///   F0330 name ; comment          code or ROM data (physical address)
///   E000:0330 name                same, segment:offset
///   ram:C4EE name                 RAM variable (offset in the firmware data segment)
///   io:0A00 name                  I/O port
class Symbols
{
public:
    bool load (const std::string& path, std::string& error);
    void addCode (std::uint32_t phys, const std::string& name) { code_[phys] = { name, {} }; }

    const std::string* code (std::uint32_t phys) const;
    const std::string* ram (std::uint16_t off) const;
    const std::string* io (std::uint16_t port) const;
    const std::string* comment (std::uint32_t phys) const;

    /// Resolves "name", "F0330", "E000:0330", "ram:C4EE" or "io:0A00".
    enum class Kind { Code, Ram, Io, None };
    Kind resolve (const std::string& s, std::uint32_t& value) const;

private:
    struct Entry { std::string name, comment; };
    std::map<std::uint32_t, Entry> code_;
    std::map<std::uint16_t, Entry> ram_, io_;
};

struct Instruction
{
    std::uint16_t cs = 0, ip = 0;
    cpu::DisasmLine line;
    int dxPort = -1;            ///< statically known DX value for IN/OUT DX
};

class Analyzer
{
public:
    explicit Analyzer (const FirmwareImage& fw) : fw_ (fw) {}

    void addEntry (std::uint16_t cs, std::uint16_t ip, bool isFunction);
    void addEntryPhys (std::uint32_t phys, std::uint16_t cs, bool isFunction);
    void run();

    /// Adds entries found by heuristics (far-pointer tables, C prologues) and re-runs.
    /// Returns the number of new entries accepted.
    int addHeuristicEntries();

    const std::map<std::uint32_t, Instruction>& instructions() const noexcept { return code_; }
    const std::set<std::uint32_t>& functions() const noexcept { return functions_; }
    const std::set<std::uint32_t>& labels() const noexcept { return labels_; }

    // Cross references: target -> referencing instruction addresses.
    std::map<std::uint32_t, std::set<std::uint32_t>> callers, jumpers;
    std::map<std::uint16_t, std::set<std::uint32_t>> ramReaders, ramWriters;   // RAM offset in kFirmwareDs
    std::map<std::uint32_t, std::set<std::uint32_t>> romDataRefs;              // CS-relative tables
    std::map<std::uint16_t, std::set<std::uint32_t>> portRefs;                 // static I/O references

    /// Writes an annotated listing of the whole ROM (code and data).
    void writeListing (std::FILE* out, const Symbols& syms) const;

    std::string describe (std::uint32_t phys, const Symbols& syms) const;

private:
    std::uint8_t byte (std::uint32_t a) const { return a >= FirmwareImage::kBase ? fw_.readPhysical (a) : 0xFF; }
    void collectRefs();
    bool plausibleCode (std::uint16_t cs, std::uint16_t ip, int minInstructions) const;
    void scanJumpTable (std::uint16_t cs, std::uint16_t table, bool calls);
    int csForAddress (std::uint32_t p) const;    // CS of the surrounding analysed code, -1 if unknown

    const FirmwareImage& fw_;
    std::vector<std::pair<std::uint16_t, std::uint16_t>> work_;
    std::map<std::uint32_t, Instruction> code_;
    std::set<std::uint32_t> functions_, labels_, jumpTables_;
    std::map<std::uint32_t, std::uint32_t> romDataTables_;     // table slot -> target
};

} // namespace za0::tools
