// SPDX-License-Identifier: MIT
#include "Analyzer.h"

#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>

namespace za0::tools {

namespace {
std::uint32_t phys (std::uint16_t s, std::uint16_t o) { return ((std::uint32_t (s) << 4) + o) & 0xFFFFF; }

std::string trim (std::string s)
{
    while (! s.empty() && std::isspace ((unsigned char) s.back())) s.pop_back();
    std::size_t i = 0;
    while (i < s.size() && std::isspace ((unsigned char) s[i])) ++i;
    return s.substr (i);
}

bool parseHex (const std::string& s, std::uint32_t& v)
{
    if (s.empty()) return false;
    char* end = nullptr;
    v = std::uint32_t (std::strtoul (s.c_str(), &end, 16));
    return *end == 0;
}
} // namespace

// ===========================================================================
// Symbols
// ===========================================================================
bool Symbols::load (const std::string& path, std::string& error)
{
    std::ifstream in (path);
    if (! in) { error = "cannot open " + path; return false; }

    std::string line;
    int n = 0;
    while (std::getline (in, line))
    {
        ++n;
        std::string comment;
        if (auto c = line.find (';'); c != std::string::npos) { comment = trim (line.substr (c + 1)); line = line.substr (0, c); }
        if (auto c = line.find ('#'); c != std::string::npos) line = line.substr (0, c);
        line = trim (line);
        if (line.empty()) continue;

        std::istringstream ss (line);
        std::string addr, name;
        ss >> addr >> name;
        if (name.empty()) { error = path + ":" + std::to_string (n) + ": missing name"; return false; }

        std::uint32_t v = 0;
        if (addr.rfind ("ram:", 0) == 0 && parseHex (addr.substr (4), v)) ram_[std::uint16_t (v)] = { name, comment };
        else if (addr.rfind ("io:", 0) == 0 && parseHex (addr.substr (3), v)) io_[std::uint16_t (v)] = { name, comment };
        else if (auto colon = addr.find (':'); colon != std::string::npos)
        {
            std::uint32_t s = 0, o = 0;
            if (! parseHex (addr.substr (0, colon), s) || ! parseHex (addr.substr (colon + 1), o))
            { error = path + ":" + std::to_string (n) + ": bad address"; return false; }
            code_[phys (std::uint16_t (s), std::uint16_t (o))] = { name, comment };
        }
        else if (parseHex (addr, v)) code_[v] = { name, comment };
        else { error = path + ":" + std::to_string (n) + ": bad address"; return false; }
    }
    return true;
}

const std::string* Symbols::code (std::uint32_t p) const { auto it = code_.find (p); return it != code_.end() ? &it->second.name : nullptr; }
const std::string* Symbols::ram (std::uint16_t o) const { auto it = ram_.find (o); return it != ram_.end() ? &it->second.name : nullptr; }
const std::string* Symbols::io (std::uint16_t p) const { auto it = io_.find (p); return it != io_.end() ? &it->second.name : nullptr; }
const std::string* Symbols::comment (std::uint32_t p) const
{
    auto it = code_.find (p);
    return (it != code_.end() && ! it->second.comment.empty()) ? &it->second.comment : nullptr;
}

Symbols::Kind Symbols::resolve (const std::string& s, std::uint32_t& v) const
{
    for (const auto& [a, e] : code_) if (e.name == s) { v = a; return Kind::Code; }
    for (const auto& [a, e] : ram_)  if (e.name == s) { v = a; return Kind::Ram; }
    for (const auto& [a, e] : io_)   if (e.name == s) { v = a; return Kind::Io; }

    if (s.rfind ("ram:", 0) == 0 && parseHex (s.substr (4), v)) return Kind::Ram;
    if (s.rfind ("io:", 0) == 0 && parseHex (s.substr (3), v)) return Kind::Io;
    if (auto colon = s.find (':'); colon != std::string::npos)
    {
        std::uint32_t sg = 0, o = 0;
        if (parseHex (s.substr (0, colon), sg) && parseHex (s.substr (colon + 1), o))
        { v = phys (std::uint16_t (sg), std::uint16_t (o)); return Kind::Code; }
    }
    if (parseHex (s, v)) return Kind::Code;
    return Kind::None;
}

// ===========================================================================
// Analyzer
// ===========================================================================
void Analyzer::addEntry (std::uint16_t cs, std::uint16_t ip, bool isFunction)
{
    if (isFunction) functions_.insert (phys (cs, ip));
    work_.push_back ({ cs, ip });
}

void Analyzer::addEntryPhys (std::uint32_t p, std::uint16_t cs, bool isFunction)
{
    const auto off = std::int64_t (p) - (std::int64_t (cs) << 4);
    if (off < 0 || off > 0xFFFF) return;
    addEntry (cs, std::uint16_t (off), isFunction);
}

void Analyzer::run()
{
    auto read = [this] (std::uint32_t a) { return byte (a); };

    while (! work_.empty())
    {
        auto [cs, ip] = work_.back();
        work_.pop_back();

        for (;;)
        {
            const auto p = phys (cs, ip);
            if (p < FirmwareImage::kBase || code_.count (p)) break;

            Instruction ins;
            ins.cs = cs;
            ins.ip = ip;
            ins.line = cpu::disassemble (read, cs, ip);
            // Not decodable, or an instruction this firmware never uses (no FPU, no debugger): stop this path.
            const auto& t = ins.line.text;
            if (t.rfind ("db ", 0) == 0 || t.rfind ("esc", 0) == 0 || t.rfind ("brkem", 0) == 0
                || t == "int 3" || t == "into" || t.rfind ("lock", 0) == 0)
                break;

            // Overlap with already-decoded code means we are mis-aligned: stop.
            bool overlap = false;
            if (auto prev = code_.lower_bound (p); prev != code_.begin())
            {
                --prev;
                if (prev->first + std::uint32_t (prev->second.line.length) > p) overlap = true;
            }
            for (int k = 1; k < ins.line.length; ++k)
                if (code_.count ((p + std::uint32_t (k)) & 0xFFFFF)) { overlap = true; break; }
            if (overlap) break;

            code_[p] = ins;
            const auto& l = ins.line;

            if (l.hasTarget)
            {
                const auto t = phys (l.targetSeg, l.targetOff);
                if (l.isCall) functions_.insert (t);
                else labels_.insert (t);
                work_.push_back ({ l.targetSeg, l.targetOff });
            }

            // Switch tables: jmp/call word [cs:bx+TABLE] (BX = index * 2).
            if (l.isIndirect)
            {
                unsigned disp = 0;
                if (std::sscanf (l.text.c_str(), "jmp word [cs:bx+%xh]", &disp) == 1
                    || std::sscanf (l.text.c_str(), "call word [cs:bx+%xh]", &disp) == 1)
                    if (disp >= 0x100) scanJumpTable (cs, std::uint16_t (disp), l.isCall);
            }

            if (l.isReturn || l.isUncondJump || l.text == "hlt" || l.text.rfind ("brkem", 0) == 0) break;
            ip = std::uint16_t (ip + l.length);
        }
    }
    collectRefs();
}

void Analyzer::collectRefs()
{
    callers.clear(); jumpers.clear(); ramReaders.clear(); ramWriters.clear(); romDataRefs.clear(); portRefs.clear();
    for (const auto& [p, ins] : code_)
    {
        const auto& l = ins.line;
        if (! l.hasTarget) continue;
        const auto t = phys (l.targetSeg, l.targetOff);
        (l.isCall ? callers : jumpers)[t].insert (p);
    }

    int dx = -1;
    std::uint32_t prevEnd = 0;

    for (auto& [p, ins] : code_)
    {
        auto& l = ins.line;

        // DX tracking within straight-line code.
        if (p != prevEnd || labels_.count (p) || functions_.count (p)) dx = -1;
        if (l.loadsDxImm) dx = l.imm;
        else if (l.text == "inc dx" && dx >= 0) dx = (dx + 1) & 0xFFFF;
        else if (l.text == "dec dx" && dx >= 0) dx = (dx - 1) & 0xFFFF;
        else if (l.text.find (" dx,") != std::string::npos && l.text.rfind ("out", 0) != 0 && l.text.rfind ("in ", 0) != 0) dx = -1;
        else if (l.text.rfind ("xchg", 0) == 0 && l.text.find ("dx") != std::string::npos) dx = -1;

        if (l.ioUsesDx && dx >= 0) { ins.dxPort = dx; portRefs[std::uint16_t (dx)].insert (p); }
        if (l.ioPort >= 0) portRefs[std::uint16_t (l.ioPort)].insert (p);
        if (l.isCall || l.isReturn) dx = -1;

        if (l.hasAbsMem)
        {
            if (l.memSeg == 1) romDataRefs[phys (ins.cs, l.absOff)].insert (p);
            else if (l.memSeg == 3 || l.memSeg == 0 || l.memSeg == 2)
            {
                // Heuristic: write if the memory operand is the destination.
                const auto comma = l.text.find (',');
                const auto bracket = l.text.find ('[');
                const bool dest = bracket != std::string::npos && (comma == std::string::npos || bracket < comma)
                                  && l.text.rfind ("cmp", 0) != 0 && l.text.rfind ("test", 0) != 0 && l.text.rfind ("push", 0) != 0;
                (dest ? ramWriters : ramReaders)[l.absOff].insert (p);
            }
        }
        prevEnd = p + std::uint32_t (l.length);
    }
}

void Analyzer::scanJumpTable (std::uint16_t cs, std::uint16_t table, bool calls)
{
    if (! jumpTables_.insert (phys (cs, table)).second) return;
    for (int i = 0; i < 256; ++i)
    {
        const auto at = phys (cs, std::uint16_t (table + 2 * i));
        if (code_.count (at)) break;                              // ran into code
        const auto t = std::uint16_t (byte (at) | (byte (at + 1) << 8));
        if (phys (cs, t) < FirmwareImage::kBase || ! plausibleCode (cs, t, 3)) break;
        romDataTables_[at] = phys (cs, t);
        (calls ? functions_ : labels_).insert (phys (cs, t));
        work_.push_back ({ cs, t });
    }
}

bool Analyzer::plausibleCode (std::uint16_t cs, std::uint16_t ip, int minInstructions) const
{
    auto read = [this] (std::uint32_t a) { return byte (a); };
    for (int n = 0; n < minInstructions; ++n)
    {
        const auto p = phys (cs, ip);
        if (p < FirmwareImage::kBase) return false;
        if (code_.count (p)) return true;                       // joins known code
        if (n > 0 && code_.lower_bound (p) != code_.begin())
        {
            auto prev = std::prev (code_.lower_bound (p));
            if (prev->first + std::uint32_t (prev->second.line.length) > p) return false;   // misaligned with known code
        }
        const auto l = cpu::disassemble (read, cs, ip);
        if (l.text.rfind ("db ", 0) == 0 || l.text.rfind ("esc", 0) == 0 || l.text == "hlt"
            || l.text.rfind ("brkem", 0) == 0 || l.text.find ("??") != std::string::npos
            || l.text.rfind ("lock", 0) == 0 || l.text == "int 3" || l.text.rfind ("into", 0) == 0)
            return false;
        if (l.isReturn || l.isUncondJump) return n + 1 >= 2;
        ip = std::uint16_t (ip + l.length);
    }
    return true;
}

int Analyzer::csForAddress (std::uint32_t p) const
{
    auto it = code_.lower_bound (p);
    int before = -1, after = -1;
    if (it != code_.end()) after = it->second.cs;
    if (it != code_.begin()) before = std::prev (it)->second.cs;
    if (before >= 0 && (after < 0 || before == after)) return before;
    return before >= 0 ? before : after;
}

int Analyzer::addHeuristicEntries()
{
    std::set<std::uint16_t> segs;
    for (const auto& [p, ins] : code_) segs.insert (ins.cs);
    segs.erase (0xFFFF);

    int added = 0;
    // 1. Far pointers (offset, segment) stored in ROM tables.
    for (std::uint32_t a = FirmwareImage::kBase; a + 3 <= 0xFFFFF; a += 2)
    {
        if (code_.count (a)) continue;
        const auto off = std::uint16_t (byte (a) | (byte (a + 1) << 8));
        const auto seg = std::uint16_t (byte (a + 2) | (byte (a + 3) << 8));
        if (! segs.count (seg)) continue;
        const auto t = phys (seg, off);
        if (t < FirmwareImage::kBase || code_.count (t) || functions_.count (t)) continue;
        if (! plausibleCode (seg, off, 6)) continue;
        addEntry (seg, off, true);
        ++added;
    }

    // 2. Compiled-C prologues in unexplored bytes: ENTER n,0  /  PUSH BP; MOV BP,SP
    for (std::uint32_t a = FirmwareImage::kBase; a + 3 <= 0xFFFFF; ++a)
    {
        const bool enter = byte (a) == 0xC8 && byte (a + 3) == 0x00;
        const bool pushBp = byte (a) == 0x55 && byte (a + 1) == 0x8B && byte (a + 2) == 0xEC;
        if (! enter && ! pushBp) continue;
        if (code_.count (a)) continue;
        if (auto it = code_.lower_bound (a); it != code_.begin())
        {
            auto prev = std::prev (it);
            if (prev->first + std::uint32_t (prev->second.line.length) > a) continue;  // inside an instruction
        }
        const int cs = csForAddress (a);
        if (cs < 0) continue;
        const auto off = std::int64_t (a) - (std::int64_t (cs) << 4);
        if (off < 0 || off > 0xFFFF) continue;
        if (! plausibleCode (std::uint16_t (cs), std::uint16_t (off), 8)) continue;
        addEntry (std::uint16_t (cs), std::uint16_t (off), true);
        ++added;
    }

    // 3. Gaps that directly follow the end of a routine (ret/jmp) and decode cleanly.
    std::vector<std::pair<std::uint16_t, std::uint16_t>> gapEntries;
    for (auto it = code_.begin(); it != code_.end(); ++it)
    {
        const auto& l = it->second.line;
        if (! (l.isReturn || l.isUncondJump)) continue;
        const auto next = it->first + std::uint32_t (l.length);
        if (code_.count (next) || next > 0xFFFFF) continue;
        // Skip alignment padding (NOP / 00 / FF bytes).
        std::uint32_t start = next;
        while (start < next + 4 && (byte (start) == 0x90 || byte (start) == 0x00 || byte (start) == 0xFF)) ++start;
        if (code_.count (start)) continue;
        const auto cs = it->second.cs;
        const auto off = std::int64_t (start) - (std::int64_t (cs) << 4);
        if (off < 0 || off > 0xFFFF) continue;
        if (plausibleCode (cs, std::uint16_t (off), 12)) gapEntries.push_back ({ cs, std::uint16_t (off) });
    }
    for (auto [cs, ip] : gapEntries) { addEntry (cs, ip, true); ++added; }

    run();
    return added;
}

std::string Analyzer::describe (std::uint32_t p, const Symbols& syms) const
{
    char b[32];
    std::string s;
    // Find the enclosing function: nearest function entry at or below.
    auto it = functions_.upper_bound (p);
    if (it != functions_.begin())
    {
        --it;
        if (auto n = syms.code (*it)) s = *n;
        else { std::snprintf (b, sizeof b, "sub_%05X", *it); s = b; }
        if (*it != p) { std::snprintf (b, sizeof b, "+%X", p - *it); s += b; }
    }
    std::snprintf (b, sizeof b, " (%05X)", p);
    return s + b;
}

void Analyzer::writeListing (std::FILE* out, const Symbols& syms) const
{
    auto name = [&] (std::uint32_t p, const char* prefix) -> std::string
    {
        if (auto n = syms.code (p)) return *n;
        char b[24];
        std::snprintf (b, sizeof b, "%s_%05X", prefix, p);
        return b;
    };

    std::fprintf (out, "; ZA0 firmware listing (rev 19) - generated by za0-cli analyze\n");
    std::fprintf (out, "; %zu instructions, %zu functions\n\n", code_.size(), functions_.size());

    std::uint32_t a = FirmwareImage::kBase;
    while (a <= 0xFFFFF)
    {
        auto it = code_.find (a);
        if (it == code_.end())
        {
            // Data run until next instruction.
            auto next = code_.lower_bound (a);
            const std::uint32_t endData = next == code_.end() ? 0x100000 : next->first;
            while (a < endData)
            {
                const std::uint32_t n = std::min<std::uint32_t> (16, endData - a);
                std::string hexs, asc;
                char b[8];
                for (std::uint32_t k = 0; k < n; ++k)
                {
                    const auto v = byte (a + k);
                    std::snprintf (b, sizeof b, "%02X ", v);
                    hexs += b;
                    asc += (v >= 32 && v < 127) ? char (v) : '.';
                }
                std::string label;
                if (auto nm = syms.code (a)) label = "  ; " + *nm;
                auto refs = romDataRefs.find (a);
                if (refs != romDataRefs.end()) label += "  ; data ref x" + std::to_string (refs->second.size());
                std::fprintf (out, "%05X              db %-48s ; %s%s\n", a, hexs.c_str(), asc.c_str(), label.c_str());
                a += n;
            }
            continue;
        }

        const auto& ins = it->second;
        if (functions_.count (a))
        {
            const auto c = callers.find (a);
            std::fprintf (out, "\n; ============================================================\n");
            std::fprintf (out, "%s:   ; %04X:%04X, %zu caller(s)", name (a, "sub").c_str(), ins.cs, ins.ip,
                          c == callers.end() ? std::size_t (0) : c->second.size());
            if (auto cm = syms.comment (a)) std::fprintf (out, " - %s", cm->c_str());
            std::fprintf (out, "\n");
        }
        else if (labels_.count (a) || syms.code (a))
            std::fprintf (out, "%s:\n", name (a, "loc").c_str());

        std::string bytes;
        char b[8];
        for (int k = 0; k < ins.line.length && k < 6; ++k)
        {
            std::snprintf (b, sizeof b, "%02X", byte (a + std::uint32_t (k)));
            bytes += b;
        }

        std::string note;
        const auto& l = ins.line;
        if (l.hasTarget)
        {
            const auto t = phys (l.targetSeg, l.targetOff);
            note = name (t, l.isCall ? "sub" : "loc");
        }
        if (l.hasAbsMem && l.memSeg != 1)
            if (auto n = syms.ram (l.absOff)) note += (note.empty() ? "" : ", ") + *n;
        int port = l.ioPort >= 0 ? l.ioPort : ins.dxPort;
        if (port >= 0)
        {
            std::snprintf (b, sizeof b, "%04X", port);
            note += (note.empty() ? "io " : ", io ") + std::string (b);
            if (auto n = syms.io (std::uint16_t (port))) note += " " + *n;
        }
        if (! functions_.count (a)) if (auto cm = syms.comment (a)) note += (note.empty() ? "" : " - ") + *cm;

        std::fprintf (out, "%05X %-12s     %-40s%s%s\n", a, bytes.c_str(), l.text.c_str(), note.empty() ? "" : "; ", note.c_str());
        a += std::uint32_t (l.length);
    }
}

} // namespace za0::tools
