// SPDX-License-Identifier: MIT
#include "TraceMachine.h"

#include "cpu/V30Disasm.h"

#include <cstdio>
#include <cstdlib>

namespace z1::tools {

bool parseRange (const std::string& s, Range& r)
{
    char* end = nullptr;
    r.lo = std::uint32_t (std::strtoul (s.c_str(), &end, 16));
    if (end == s.c_str()) return false;
    r.hi = r.lo;
    if (*end == '-')
    {
        const char* start = end + 1;
        r.hi = std::uint32_t (std::strtoul (start, &end, 16));
        if (end == start) return false;
    }
    return *end == 0 && r.hi >= r.lo;
}

TraceMachine::TraceMachine (const FirmwareImage& fw)
    : fw_ (fw), v50_ (*this)
{
    ioReadValues[0x0300] = 0x00;    // sound chip "busy" register: always ready (H13)
    v50_.reset();
}

void TraceMachine::scheduleMidi (std::uint64_t atClock, std::vector<std::uint8_t> bytes)
{
    midiSchedule_.emplace (atClock, std::move (bytes));
}

bool TraceMachine::traced (const std::vector<Range>& rs, std::uint32_t v) const
{
    for (const auto& r : rs)
        if (r.contains (v)) return true;
    return false;
}

std::string TraceMachine::callStack() const
{
    std::string s;
    char b[24];
    for (auto it = stack_.rbegin(); it != stack_.rend() && it - stack_.rbegin() < 6; ++it)
    {
        std::snprintf (b, sizeof b, (*it & 0x80000000u) ? " <int@%05X" : " <%05X", *it & 0xFFFFF);
        s += b;
    }
    return s;
}

void TraceMachine::logAccess (const char* what, std::uint32_t addr, std::uint8_t v)
{
    std::printf ("%12llu  %05X  %s %05X = %02X  stack:%s\n",
                 (unsigned long long) clock_, pc_, what, addr, v, callStack().c_str());
}

// --- memory map (see doc/re/memory-map.md) ---------------------------------
std::uint8_t TraceMachine::memRead8 (std::uint32_t a)
{
    std::uint8_t v;
    if (a < 0x10000) v = ram_[a];
    else if (a >= FirmwareImage::kBase) v = fw_.readPhysical (a);
    else if (a >= 0x50000 && a < 0x60000) v = (a & 1) ? 0xFF : card_[(a - 0x50000) >> 1];   // 8-bit card on D0-D7
    else { ++unmappedReads[a]; v = 0xFF; }

    if (! traceMem.empty() && traced (traceMem, a)) logAccess ("rd mem", a, v);
    return v;
}

void TraceMachine::memWrite8 (std::uint32_t a, std::uint8_t v)
{
    if (! traceMem.empty() && traced (traceMem, a)) logAccess ("WR mem", a, v);

    if (a < 0x10000) ram_[a] = v;
    else if (a >= 0x50000 && a < 0x60000) { if (! (a & 1)) card_[(a - 0x50000) >> 1] = v; }
    else if (a < FirmwareImage::kBase) ++unmappedWrites[a];
}

std::uint8_t TraceMachine::ioRead8 (std::uint16_t p)
{
    ioReaders[p].insert (pc_);
    ++ioReadCount[p];
    const auto it = ioReadValues.find (p);
    const std::uint8_t v = it != ioReadValues.end() ? it->second : openBus;
    if (! traceIo.empty() && traced (traceIo, p)) logAccess ("rd io ", p, v);
    return v;
}

void TraceMachine::ioWrite8 (std::uint16_t p, std::uint8_t v)
{
    ioWriters[p].insert (pc_);
    ++ioWriteCount[p];
    if (! traceIo.empty() && traced (traceIo, p)) logAccess ("WR io ", p, v);
}

// --- execution ---------------------------------------------------------------
void TraceMachine::run (std::uint64_t clocks)
{
    auto& cpu = v50_.cpu();
    auto read = [this] (std::uint32_t a) { return memRead8 (a); };
    v50_.scu().setTxCallback ([this] (std::uint8_t b) { midiOut.push_back (b); });

    const std::uint64_t end = clock_ + clocks;
    bool pendingIndirect = false;

    // Disassembly cache: instruction class per address (ROM is immutable).
    std::unordered_map<std::uint32_t, cpu::DisasmLine> cache;

    while (clock_ < end)
    {
        while (! midiSchedule_.empty() && midiSchedule_.begin()->first <= clock_)
        {
            for (auto b : midiSchedule_.begin()->second) v50_.scu().receive (b);
            midiSchedule_.erase (midiSchedule_.begin());
        }

        const std::uint16_t cs = cpu.seg (cpu::V30::CS);
        pc_ = ((std::uint32_t (cs) << 4) + cpu.ip()) & 0xFFFFF;

        auto& info = coverage[pc_];
        if (info.count++ == 0) { info.cs = cs; info.ds = cpu.seg (cpu::V30::DS); }
        if (pendingIndirect) { indirectTargets.insert (pc_); pendingIndirect = false; }

        const bool halted = cpu.isHalted();
        const cpu::DisasmLine* line = nullptr;
        if (! halted && pc_ >= FirmwareImage::kBase)
        {
            auto it = cache.find (pc_);
            if (it == cache.end())
            {
                // Temporarily disable tracing side effects while decoding.
                auto savedIo = std::move (traceMem);
                traceMem.clear();
                it = cache.emplace (pc_, cpu::disassemble (read, cs, cpu.ip())).first;
                traceMem = std::move (savedIo);
            }
            line = &it->second;
        }

        const std::uint32_t retAddr = line ? ((std::uint32_t (cs) << 4) + std::uint16_t (cpu.ip() + line->length)) & 0xFFFFF : 0;
        clock_ += std::uint64_t (v50_.run (1));

        if (cpu.lastStepWasInterrupt())
        {
            stack_.push_back (pc_ | 0x80000000u);   // interrupt frame, marked
            if (stack_.size() > 64) stack_.erase (stack_.begin());
            const std::uint32_t entry = ((std::uint32_t (cpu.seg (cpu::V30::CS)) << 4) + cpu.ip()) & 0xFFFFF;
            interruptEntries.insert (entry);
        }
        else if (line)
        {
            if (line->isCall)
            {
                stack_.push_back (retAddr);
                if (stack_.size() > 64) stack_.erase (stack_.begin());
            }
            else if (line->isReturn && ! stack_.empty())
                stack_.pop_back();
            if (line->isIndirect) pendingIndirect = true;
        }
    }
}

} // namespace z1::tools
