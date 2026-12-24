// SPDX-License-Identifier: MIT
//
// Instrumented wrapper around machine::M1Machine for reverse engineering:
// execution coverage, I/O statistics, live traces with a shadow call stack,
// and a schedule of user actions (switches, keys, MIDI) at given clocks.
#pragma once

#include "cpu/V30Disasm.h"
#include "machine/M1Machine.h"
#include "rom/RomSet.h"

#include <cstdint>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

namespace za0::tools {

struct Range
{
    std::uint32_t lo = 0, hi = 0;
    bool contains (std::uint32_t v) const noexcept { return v >= lo && v <= hi; }
};

/// Parses "0A00", "0A00-0A0E", "C4EE" (hexadecimal).
bool parseRange (const std::string& s, Range& r);

class TraceMachine final : private machine::Probe
{
public:
    explicit TraceMachine (const FirmwareImage& fw);

    // --- configuration ---
    std::vector<Range> traceIo, traceMem;      ///< ranges logged live
    bool instrument = true;                    ///< coverage + call stack (slower)

    using Action = std::function<void (machine::M1Machine&)>;
    void schedule (std::uint64_t atClock, Action action);
    void scheduleMidi (std::uint64_t atClock, std::vector<std::uint8_t> bytes);

    /// Called after each slice (at most every `sliceClocks`) when set.
    std::function<void (TraceMachine&)> onSlice;
    std::uint64_t sliceClocks = 8000;
    /// Replaces M1Machine::run for the non-instrumented slices when set (audio rendering).
    std::function<void (std::uint64_t clocks)> runner;

    void run (std::uint64_t clocks);

    // --- results ---
    struct ExecInfo { std::uint16_t cs = 0, ds = 0; std::uint32_t count = 0; };
    std::unordered_map<std::uint32_t, ExecInfo> coverage;        ///< executed instruction addresses
    std::set<std::uint32_t> indirectTargets;                      ///< entries reached via indirect call/jmp
    std::set<std::uint32_t> interruptEntries;                     ///< interrupt handlers actually taken
    std::map<std::uint16_t, std::set<std::uint32_t>> ioReaders, ioWriters;   ///< port -> instructions
    std::map<std::uint16_t, std::uint64_t> ioReadCount, ioWriteCount;
    std::map<std::uint32_t, std::uint64_t> unmappedReads, unmappedWrites;
    std::vector<std::uint8_t> midiOut;

    machine::M1Machine& machine() noexcept { return m_; }
    cpu::V50& v50() noexcept { return m_.v50(); }
    const std::vector<std::uint8_t>& ram() const noexcept { return m_.ram(); }
    std::uint64_t clock() const noexcept { return m_.clock(); }
    std::uint32_t pc() const noexcept { return pc_; }
    std::string callStack() const;

private:
    void ioAccess (std::uint16_t port, std::uint8_t value, bool write) override;
    void memAccess (std::uint32_t address, std::uint8_t value, bool write) override;
    bool traced (const std::vector<Range>& rs, std::uint32_t v) const;
    void logAccess (const char* what, std::uint32_t addr, std::uint8_t v);
    void runInstrumented (std::uint64_t until);
    void runEvents();

    machine::M1Machine m_;
    std::uint32_t pc_ = 0;
    std::vector<std::uint32_t> stack_;                 // shadow call stack (return addresses)
    std::multimap<std::uint64_t, Action> schedule_;
    std::unordered_map<std::uint32_t, cpu::DisasmLine> decodeCache_;
    bool pendingIndirect_ = false;
};

} // namespace za0::tools
