// SPDX-License-Identifier: MIT
//
// z1-cli: headless tool for reverse engineering and tests.
//
//   z1-cli info     --roms DIR
//   z1-cli dump     --roms DIR FILE                       interleaved 128 KiB image
//   z1-cli disasm   --roms DIR SEG:OFF [COUNT]            linear disassembly
//   z1-cli boot     --roms DIR [options]                  run the firmware, report I/O
//   z1-cli analyze  --roms DIR [options] [--out FILE]     recursive listing with symbols
//   z1-cli xref     --roms DIR [options] TARGET...        who calls / reads / writes TARGET
//
// Common options for boot/analyze/xref:
//   --clocks N           CPU clocks to run (default 80000000 = 10 s)
//   --open-bus HEX       value read from unknown ports (default 00)
//   --io PORT=HEX        fixed value for a port (repeatable)
//   --trace-io RANGE     log accesses to ports in RANGE live, with call stack (repeatable)
//   --trace-mem RANGE    log accesses to physical memory in RANGE (repeatable)
//   --syx FILE[@CLOCK]   send a SysEx file on MIDI IN at CLOCK (default 5 s)
//   --symbols FILE       symbol file (default doc/re/symbols.txt if present)
//   --dump-ram FILE      write the 64 KiB RAM at the end of the run
#include "Analyzer.h"
#include "TraceMachine.h"

#include "cpu/V30Disasm.h"
#include "rom/RomSet.h"
#include "rom/Sha1.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

using namespace z1;
using namespace z1::tools;

namespace {

void usage()
{
    std::puts ("usage: z1-cli <info|dump|disasm|boot|analyze|xref> --roms DIR [options]\n"
               "  dump FILE | disasm SEG:OFF [COUNT] | xref TARGET...\n"
               "options: --clocks N --open-bus HEX --io PORT=HEX --trace-io RANGE --trace-mem RANGE\n"
               "         --syx FILE[@CLOCK] --symbols FILE --out FILE --dump-ram FILE");
}

struct Options
{
    std::string command, romDir, symbolsPath, outPath, ramDump;
    std::vector<std::string> positional;
    std::uint64_t clocks = 80'000'000;
    int openBus = 0x00;
    std::vector<std::pair<std::uint16_t, std::uint8_t>> ioValues;
    std::vector<Range> traceIo, traceMem;
    std::vector<std::pair<std::string, std::uint64_t>> syx;
};

bool parseArgs (int argc, char** argv, Options& o)
{
    if (argc < 2) return false;
    o.command = argv[1];
    for (int i = 2; i < argc; ++i)
    {
        const std::string a = argv[i];
        auto next = [&] () -> const char* { return i + 1 < argc ? argv[++i] : nullptr; };
        const char* v = nullptr;

        if (a == "--roms" && (v = next()))           o.romDir = v;
        else if (a == "--symbols" && (v = next()))   o.symbolsPath = v;
        else if (a == "--out" && (v = next()))       o.outPath = v;
        else if (a == "--dump-ram" && (v = next()))  o.ramDump = v;
        else if (a == "--clocks" && (v = next()))    o.clocks = std::strtoull (v, nullptr, 0);
        else if (a == "--open-bus" && (v = next()))  o.openBus = int (std::strtol (v, nullptr, 16));
        else if (a == "--io" && (v = next()))
        {
            unsigned port = 0, val = 0;
            if (std::sscanf (v, "%x=%x", &port, &val) != 2) return false;
            o.ioValues.push_back ({ std::uint16_t (port), std::uint8_t (val) });
        }
        else if ((a == "--trace-io" || a == "--trace-mem") && (v = next()))
        {
            Range r;
            if (! parseRange (v, r)) return false;
            (a == "--trace-io" ? o.traceIo : o.traceMem).push_back (r);
        }
        else if (a == "--syx" && (v = next()))
        {
            std::string s = v;
            std::uint64_t at = 40'000'000;
            if (auto p = s.rfind ('@'); p != std::string::npos) { at = std::strtoull (s.c_str() + p + 1, nullptr, 0); s = s.substr (0, p); }
            o.syx.push_back ({ s, at });
        }
        else if (a.rfind ("--", 0) == 0) return false;
        else o.positional.push_back (a);
    }
    return ! o.romDir.empty();
}

bool loadSymbols (const Options& o, Symbols& syms)
{
    std::string path = o.symbolsPath;
    if (path.empty())
    {
        path = "doc/re/symbols.txt";
        if (! std::ifstream (path).good()) return true;
    }
    std::string err;
    if (! syms.load (path, err)) { std::fprintf (stderr, "error: %s\n", err.c_str()); return false; }
    return true;
}

bool runMachine (const Options& o, TraceMachine& m)
{
    m.openBus = std::uint8_t (o.openBus);
    for (auto [p, v] : o.ioValues) m.ioReadValues[p] = v;
    m.traceIo = o.traceIo;
    m.traceMem = o.traceMem;
    for (const auto& [file, at] : o.syx)
    {
        std::vector<std::uint8_t> data;
        if (! readFile (file, data)) { std::fprintf (stderr, "error: cannot read %s\n", file.c_str()); return false; }
        m.scheduleMidi (at, std::move (data));
    }
    m.run (o.clocks);
    if (! o.ramDump.empty())
    {
        std::FILE* f = std::fopen (o.ramDump.c_str(), "wb");
        if (! f) { std::fprintf (stderr, "error: cannot write %s\n", o.ramDump.c_str()); return false; }
        std::fwrite (m.ram().data(), 1, m.ram().size(), f);
        std::fclose (f);
    }
    return true;
}

// ---------------------------------------------------------------------------
int cmdInfo (const FirmwareImage& fw)
{
    const auto& b = fw.bytes();
    std::printf ("%s: %u bytes at %05X-%05X\n", kFirmwareRev19.name, FirmwareImage::kSize,
                 FirmwareImage::kBase, FirmwareImage::kBase + FirmwareImage::kSize - 1);
    std::printf ("image sha1: %s\n", Sha1::toHex (Sha1::of (b.data(), b.size())).c_str());
    std::printf ("reset vector (FFFF0):");
    for (std::uint32_t a = 0xFFFF0; a < 0xFFFF5; ++a) std::printf (" %02X", fw.readPhysical (a));
    std::printf ("\n");
    return 0;
}

int cmdDump (const FirmwareImage& fw, const Options& o)
{
    if (o.positional.empty()) { usage(); return 2; }
    std::FILE* f = std::fopen (o.positional[0].c_str(), "wb");
    if (! f) { std::fprintf (stderr, "error: cannot write %s\n", o.positional[0].c_str()); return 1; }
    std::fwrite (fw.bytes().data(), 1, fw.bytes().size(), f);
    std::fclose (f);
    return 0;
}

int cmdDisasm (const FirmwareImage& fw, const Options& o)
{
    unsigned seg = 0, off = 0;
    if (o.positional.empty() || std::sscanf (o.positional[0].c_str(), "%x:%x", &seg, &off) != 2) { usage(); return 2; }
    const long count = o.positional.size() > 1 ? std::strtol (o.positional[1].c_str(), nullptr, 0) : 32;

    auto read = [&] (std::uint32_t a) -> std::uint8_t { return a >= FirmwareImage::kBase ? fw.readPhysical (a) : 0xFF; };
    auto ip = std::uint16_t (off);
    for (long n = 0; n < count; ++n)
    {
        const auto l = cpu::disassemble (read, std::uint16_t (seg), ip);
        std::printf ("%04X:%04X  ", seg, ip);
        for (int k = 0; k < 7; ++k)
            k < l.length ? std::printf ("%02X ", read (((std::uint32_t (seg) << 4) + std::uint16_t (ip + k)) & 0xFFFFF))
                         : std::printf ("   ");
        std::printf (" %s\n", l.text.c_str());
        ip = std::uint16_t (ip + l.length);
    }
    return 0;
}

int cmdBoot (const FirmwareImage& fw, const Options& o)
{
    TraceMachine m (fw);
    if (! runMachine (o, m)) return 1;

    auto& c = m.v50().cpu();
    std::printf ("\nafter %llu clocks: CS:IP=%04X:%04X SP=%04X halted=%d IMR=%02X ISR=%02X\n",
                 (unsigned long long) m.clock(), c.seg (1), c.ip(), c.reg (4), c.isHalted(),
                 m.v50().icu().imr(), m.v50().icu().isr());

    std::printf ("\n%-6s %10s %10s  instructions\n", "port", "reads", "writes");
    std::set<std::uint16_t> ports;
    for (auto& [p, n] : m.ioReadCount) ports.insert (p);
    for (auto& [p, n] : m.ioWriteCount) ports.insert (p);
    for (auto p : ports)
    {
        if (p < 0x20 || p >= 0xFFF0) continue;      // on-chip V50 units
        std::printf ("%04X   %10llu %10llu ", p, (unsigned long long) m.ioReadCount[p], (unsigned long long) m.ioWriteCount[p]);
        std::set<std::uint32_t> pcs = m.ioReaders[p];
        pcs.insert (m.ioWriters[p].begin(), m.ioWriters[p].end());
        int k = 0;
        for (auto pc : pcs) { if (k++ == 6) { std::printf (" ..."); break; } std::printf (" %05X", pc); }
        std::printf ("\n");
    }

    auto dumpMap = [] (const char* what, const std::map<std::uint32_t, std::uint64_t>& mm)
    {
        if (mm.empty()) return;
        std::printf ("%s:", what);
        int k = 0;
        for (const auto& [a, n] : mm) { if (k++ == 24) { std::printf (" ..."); break; } std::printf (" %05X(%llu)", a, (unsigned long long) n); }
        std::printf ("\n");
    };
    dumpMap ("unmapped reads ", m.unmappedReads);
    dumpMap ("unmapped writes", m.unmappedWrites);

    std::printf ("coverage: %zu instruction addresses, %zu interrupt entries, %zu indirect targets\n",
                 m.coverage.size(), m.interruptEntries.size(), m.indirectTargets.size());
    std::printf ("interrupt entries:");
    for (auto p : m.interruptEntries) std::printf (" %05X", p);
    std::printf ("\n");
    if (! m.midiOut.empty())
    {
        std::printf ("MIDI OUT (%zu bytes):", m.midiOut.size());
        for (std::size_t i = 0; i < m.midiOut.size() && i < 64; ++i) std::printf (" %02X", m.midiOut[i]);
        std::printf ("\n");
    }
    return 0;
}

/// Seeds the analyzer with the reset vector, the IVT built by the firmware and the dynamic coverage.
void seedAnalyzer (Analyzer& an, TraceMachine& m)
{
    an.addEntry (0xFFFF, 0x0000, true);

    // Interrupt vectors installed in RAM by the firmware.
    const auto& ram = m.ram();
    for (int v = 0; v < 256; ++v)
    {
        const std::uint16_t off = std::uint16_t (ram[std::size_t (v * 4)] | (ram[std::size_t (v * 4 + 1)] << 8));
        const std::uint16_t seg = std::uint16_t (ram[std::size_t (v * 4 + 2)] | (ram[std::size_t (v * 4 + 3)] << 8));
        if (((std::uint32_t (seg) << 4) + off) >= FirmwareImage::kBase) an.addEntry (seg, off, true);
    }
    for (auto p : m.interruptEntries) an.addEntryPhys (p, m.coverage[p].cs, true);
    for (auto p : m.indirectTargets)  an.addEntryPhys (p, m.coverage[p].cs, true);
    for (const auto& [p, info] : m.coverage)
        if (p >= FirmwareImage::kBase) an.addEntryPhys (p, info.cs, false);
    an.run();

    // Heuristic passes until nothing new is found.
    for (int pass = 0; pass < 8; ++pass)
        if (an.addHeuristicEntries() == 0) break;
}

int cmdAnalyze (const FirmwareImage& fw, const Options& o)
{
    Symbols syms;
    if (! loadSymbols (o, syms)) return 1;

    TraceMachine m (fw);
    if (! runMachine (o, m)) return 1;

    Analyzer an (fw);
    seedAnalyzer (an, m);

    std::FILE* out = stdout;
    if (! o.outPath.empty() && ! (out = std::fopen (o.outPath.c_str(), "w")))
    { std::fprintf (stderr, "error: cannot write %s\n", o.outPath.c_str()); return 1; }
    an.writeListing (out, syms);
    if (out != stdout) std::fclose (out);

    std::size_t codeBytes = 0;
    for (const auto& [p, ins] : an.instructions()) codeBytes += std::size_t (ins.line.length);
    std::fprintf (stderr, "%zu instructions (%zu bytes of code, %.1f%% of ROM), %zu functions, %zu executed addresses\n",
                  an.instructions().size(), codeBytes, 100.0 * double (codeBytes) / FirmwareImage::kSize,
                  an.functions().size(), m.coverage.size());

    // Port summary (static + dynamic).
    std::fprintf (stderr, "external ports referenced statically:");
    for (const auto& [port, refs] : an.portRefs)
        if (port >= 0x20 && port < 0xFFF0) std::fprintf (stderr, " %04X", port);
    std::fprintf (stderr, "\n");
    return 0;
}

int cmdXref (const FirmwareImage& fw, const Options& o)
{
    Symbols syms;
    if (! loadSymbols (o, syms)) return 1;
    if (o.positional.empty()) { usage(); return 2; }

    TraceMachine m (fw);
    if (! runMachine (o, m)) return 1;
    Analyzer an (fw);
    seedAnalyzer (an, m);

    auto list = [&] (const char* what, const std::set<std::uint32_t>& refs)
    {
        for (auto r : refs) std::printf ("  %-6s %s\n", what, an.describe (r, syms).c_str());
    };

    for (const auto& t : o.positional)
    {
        std::uint32_t v = 0;
        const auto kind = syms.resolve (t, v);
        std::printf ("%s:\n", t.c_str());
        switch (kind)
        {
            case Symbols::Kind::Code:
                if (auto it = an.callers.find (v); it != an.callers.end()) list ("call", it->second);
                if (auto it = an.jumpers.find (v); it != an.jumpers.end()) list ("jump", it->second);
                if (auto it = an.romDataRefs.find (v); it != an.romDataRefs.end()) list ("data", it->second);
                break;
            case Symbols::Kind::Ram:
                if (auto it = an.ramReaders.find (std::uint16_t (v)); it != an.ramReaders.end()) list ("read", it->second);
                if (auto it = an.ramWriters.find (std::uint16_t (v)); it != an.ramWriters.end()) list ("write", it->second);
                break;
            case Symbols::Kind::Io:
            {
                if (auto it = an.portRefs.find (std::uint16_t (v)); it != an.portRefs.end()) list ("static", it->second);
                if (auto it = m.ioReaders.find (std::uint16_t (v)); it != m.ioReaders.end()) list ("rd(dyn)", it->second);
                if (auto it = m.ioWriters.find (std::uint16_t (v)); it != m.ioWriters.end()) list ("wr(dyn)", it->second);
                break;
            }
            default:
                std::printf ("  unknown target\n");
                break;
        }
    }
    return 0;
}

} // namespace

int main (int argc, char** argv)
{
    Options o;
    if (! parseArgs (argc, argv, o)) { usage(); return 2; }

    std::string error;
    auto fw = FirmwareImage::load (o.romDir, kFirmwareRev19, error);
    if (! fw.isValid()) { std::fprintf (stderr, "error: %s\n", error.c_str()); return 1; }

    if (o.command == "info")    return cmdInfo (fw);
    if (o.command == "dump")    return cmdDump (fw, o);
    if (o.command == "disasm")  return cmdDisasm (fw, o);
    if (o.command == "boot")    return cmdBoot (fw, o);
    if (o.command == "analyze") return cmdAnalyze (fw, o);
    if (o.command == "xref")    return cmdXref (fw, o);
    usage();
    return 2;
}
