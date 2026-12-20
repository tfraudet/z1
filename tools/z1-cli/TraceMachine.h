// SPDX-License-Identifier: MIT
//
// Instrumented machine used for reverse engineering: V50 + RAM/ROM/card with the
// memory map known so far, a logging I/O space, execution coverage and a shadow
// call stack. Not used by the plugin (see src/machine for the real machine).
#pragma once

#include "cpu/V50.h"
#include "rom/RomSet.h"

#include <cstdint>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

namespace z1::tools {

struct Range
{
    std::uint32_t lo = 0, hi = 0;
    bool contains (std::uint32_t v) const noexcept { return v >= lo && v <= hi; }
};

/// Parses "0A00", "0A00-0A0E", "C4EE" (hexadecimal).
bool parseRange (const std::string& s, Range& r);

class TraceMachine final : public cpu::Bus
{
public:
    explicit TraceMachine (const FirmwareImage& fw);

    // --- configuration ---
    std::uint8_t openBus = 0x00;                         ///< value read from unknown ports
    std::map<std::uint16_t, std::uint8_t> ioReadValues;  ///< fixed values for given ports
    std::vector<Range> traceIo, traceMem;                ///< ranges logged live

    /// Queues MIDI bytes on the serial input at the given CPU clock.
    void scheduleMidi (std::uint64_t atClock, std::vector<std::uint8_t> bytes);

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

    cpu::V50& v50() noexcept { return v50_; }
    const std::vector<std::uint8_t>& ram() const noexcept { return ram_; }
    std::uint64_t clock() const noexcept { return clock_; }
    std::uint32_t pc() const noexcept { return pc_; }
    std::string callStack() const;

    // cpu::Bus
    std::uint8_t memRead8 (std::uint32_t a) override;
    void memWrite8 (std::uint32_t a, std::uint8_t v) override;
    std::uint8_t ioRead8 (std::uint16_t p) override;
    void ioWrite8 (std::uint16_t p, std::uint8_t v) override;

private:
    bool traced (const std::vector<Range>& rs, std::uint32_t v) const;
    void logAccess (const char* what, std::uint32_t addr, std::uint8_t v);

    const FirmwareImage& fw_;
    std::vector<std::uint8_t> ram_ = std::vector<std::uint8_t> (0x10000, 0);
    std::vector<std::uint8_t> card_ = std::vector<std::uint8_t> (0x8000, 0xFF);
    cpu::V50 v50_;
    std::uint64_t clock_ = 0;
    std::uint32_t pc_ = 0;
    std::vector<std::uint32_t> stack_;                 // shadow call stack (return addresses)
    std::multimap<std::uint64_t, std::vector<std::uint8_t>> midiSchedule_;
};

} // namespace z1::tools
