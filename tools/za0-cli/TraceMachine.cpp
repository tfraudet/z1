// SPDX-License-Identifier: MIT
#include "TraceMachine.h"

#include "cpu/V30Disasm.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>

namespace za0::tools {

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
    : m_ (fw)
{
    m_.setMidiOut ([this] (std::uint8_t b) { midiOut.push_back (b); });
}

void TraceMachine::schedule (std::uint64_t atClock, Action action)
{
    schedule_.emplace (atClock, std::move (action));
}

void TraceMachine::scheduleMidi (std::uint64_t atClock, std::vector<std::uint8_t> bytes)
{
    schedule (atClock, [b = std::move (bytes)] (machine::M1Machine& m) { for (auto x : b) m.midiIn (x); });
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
                 (unsigned long long) m_.clock(), pc_, what, addr, v, callStack().c_str());
}

void TraceMachine::ioAccess (std::uint16_t p, std::uint8_t v, bool write)
{
    if (write) { ioWriters[p].insert (pc_); ++ioWriteCount[p]; }
    else       { ioReaders[p].insert (pc_); ++ioReadCount[p]; }
    if (! traceIo.empty() && traced (traceIo, p)) logAccess (write ? "WR io " : "rd io ", p, v);
}

void TraceMachine::memAccess (std::uint32_t a, std::uint8_t v, bool write)
{
    const bool mapped = a < machine::M1Machine::kRamSize || a >= FirmwareImage::kBase
                        || (a >= 0x50000 && a < 0x60000);
    if (! mapped) ++(write ? unmappedWrites : unmappedReads)[a];
    if (! traceMem.empty() && traced (traceMem, a)) logAccess (write ? "WR mem" : "rd mem", a, v);
}

void TraceMachine::runEvents()
{
    while (! schedule_.empty() && schedule_.begin()->first <= m_.clock())
    {
        auto action = std::move (schedule_.begin()->second);
        schedule_.erase (schedule_.begin());
        action (m_);
    }
}

void TraceMachine::run (std::uint64_t clocks)
{
    const bool needProbe = instrument || ! traceIo.empty() || ! traceMem.empty();
    m_.setProbe (needProbe ? static_cast<machine::Probe*> (this) : nullptr);

    const std::uint64_t end = m_.clock() + clocks;
    while (m_.clock() < end)
    {
        runEvents();
        std::uint64_t until = std::min (end, m_.clock() + sliceClocks);
        if (! schedule_.empty()) until = std::min (until, std::max (schedule_.begin()->first, m_.clock() + 1));

        if (needProbe) runInstrumented (until);
        else if (runner) runner (until - m_.clock());
        else m_.run (std::int64_t (until - m_.clock()));

        if (onSlice) onSlice (*this);
    }
    m_.setProbe (nullptr);
}

void TraceMachine::runInstrumented (std::uint64_t until)
{
    auto& cpu = m_.v50().cpu();
    auto peek = [this] (std::uint32_t a) { return m_.peek (a); };

    while (m_.clock() < until)
    {
        const std::uint16_t cs = cpu.seg (cpu::V30::CS);
        pc_ = ((std::uint32_t (cs) << 4) + cpu.ip()) & 0xFFFFF;

        const cpu::DisasmLine* line = nullptr;
        if (instrument)
        {
            auto& info = coverage[pc_];
            if (info.count++ == 0) { info.cs = cs; info.ds = cpu.seg (cpu::V30::DS); }
            if (pendingIndirect_) { indirectTargets.insert (pc_); pendingIndirect_ = false; }

            if (! cpu.isHalted() && pc_ >= FirmwareImage::kBase)
            {
                auto it = decodeCache_.find (pc_);
                if (it == decodeCache_.end()) it = decodeCache_.emplace (pc_, cpu::disassemble (peek, cs, cpu.ip())).first;
                line = &it->second;
            }
        }

        const std::uint32_t retAddr = line ? ((std::uint32_t (cs) << 4) + std::uint16_t (cpu.ip() + line->length)) & 0xFFFFF : 0;
        m_.step();

        if (cpu.lastStepWasInterrupt())
        {
            stack_.push_back (pc_ | 0x80000000u);
            if (stack_.size() > 64) stack_.erase (stack_.begin());
            interruptEntries.insert (((std::uint32_t (cpu.seg (cpu::V30::CS)) << 4) + cpu.ip()) & 0xFFFFF);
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
            if (line->isIndirect) pendingIndirect_ = true;
        }
    }
}

} // namespace za0::tools
