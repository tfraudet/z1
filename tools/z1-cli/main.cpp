// SPDX-License-Identifier: MIT
//
// z1-cli: headless tool for reverse engineering and tests.
//
//   z1-cli info     --roms DIR
//   z1-cli dump     --roms DIR FILE                       interleaved 128 KiB image
//   z1-cli disasm   --roms DIR SEG:OFF [COUNT]            linear disassembly
//   z1-cli run      --roms DIR [options]                  run the machine, show the LCD
//   z1-cli boot     --roms DIR [options]                  run instrumented, report I/O
//   z1-cli factory-reset --roms DIR SYX --ram-out FILE    load factory data through the panel
//   z1-cli analyze  --roms DIR [options] [--out FILE]     recursive listing with symbols
//   z1-cli xref     --roms DIR [options] TARGET...        who calls / reads / writes TARGET
//
// Run options (T = time in seconds since power-on, DUR in seconds, default 0.1):
//   --seconds S | --clocks N   duration (default 10 s)
//   --press NAME@T[+DUR]       press a panel switch (names: see machine/Panel.h)
//   --switch CODE@T[+DUR]      press a switch by matrix code (hex, column*8+row)
//   --note N[:VEL]@T[+DUR]     play a key (MIDI note 36-96)
//   --midi HEX@T               send bytes on MIDI IN, e.g. 903C64@2
//   --syx FILE@T               send a SysEx file on MIDI IN
//   --adc CH=VAL[@T]           set an ADC input (hex value), at power-on or at time T
//   --ram-in FILE              battery RAM content at power-on (64 KiB)
//   --ram-out FILE             write the RAM at the end (alias --dump-ram)
//   --lcd                      print the LCD at the end
//   --lcd-changes              print the LCD each time it changes
//   --no-branding              keep the original boot banner
//   --trace-io RANGE / --trace-mem RANGE   live traces with call stack (repeatable)
//   --symbols FILE             symbol file (default doc/re/symbols.txt if present)
#include "Analyzer.h"
#include "TraceMachine.h"

#include "cpu/V30Disasm.h"
#include "machine/FactoryReset.h"
#include "machine/Panel.h"
#include "rom/RomSet.h"
#include "rom/Sha1.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <fstream>
#include <string>
#include <vector>

using namespace z1;
using namespace z1::tools;

namespace {

void usage()
{
    std::puts ("usage: z1-cli <info|dump|disasm|run|boot|factory-reset|analyze|xref> --roms DIR [options]\n"
               "  dump FILE | disasm SEG:OFF [COUNT] | factory-reset SYX | xref TARGET...\n"
               "options: --seconds S --clocks N --press NAME@T[+D] --switch CODE@T[+D] --note N[:V]@T[+D]\n"
               "         --midi HEX@T --syx FILE@T --adc CH=VAL --ram-in FILE --ram-out FILE --lcd --lcd-changes\n"
               "         --no-branding --trace-io RANGE --trace-mem RANGE --symbols FILE --out FILE");
}

constexpr double kClock = machine::M1Machine::kCpuClock;
std::uint64_t secondsToClocks (double s) { return std::uint64_t (s * kClock + 0.5); }

struct Event
{
    enum Kind { Switch, Note, Midi, Syx, Adc } kind;
    int code = 0, velocity = 100;
    double at = 0, duration = 0.1;
    std::vector<std::uint8_t> bytes;
};

struct Options
{
    std::string command, romDir, symbolsPath, outPath, ramIn, ramOut;
    std::vector<std::string> positional;
    std::uint64_t clocks = 80'000'000;
    std::vector<Range> traceIo, traceMem;
    std::vector<Event> events;
    std::vector<std::pair<int, int>> adc;
    bool lcd = false, lcdChanges = false, branding = true;
};

/// Splits "X@T+D" into X, T and D. Returns false if '@' is missing.
bool splitTimed (const std::string& s, std::string& what, double& at, double& dur)
{
    const auto p = s.rfind ('@');
    if (p == std::string::npos) return false;
    what = s.substr (0, p);
    std::string t = s.substr (p + 1);
    if (auto q = t.find ('+'); q != std::string::npos) { dur = std::atof (t.c_str() + q + 1); t = t.substr (0, q); }
    at = std::atof (t.c_str());
    return true;
}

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
        else if ((a == "--ram-out" || a == "--dump-ram") && (v = next())) o.ramOut = v;
        else if (a == "--ram-in" && (v = next()))    o.ramIn = v;
        else if (a == "--clocks" && (v = next()))    o.clocks = std::strtoull (v, nullptr, 0);
        else if (a == "--seconds" && (v = next()))   o.clocks = secondsToClocks (std::atof (v));
        else if (a == "--lcd")                       o.lcd = true;
        else if (a == "--lcd-changes")               o.lcdChanges = true;
        else if (a == "--no-branding")               o.branding = false;
        else if (a == "--adc" && (v = next()))
        {
            unsigned ch = 0, val = 0;
            if (std::sscanf (v, "%u=%x", &ch, &val) != 2) return false;
            if (const char* at = std::strchr (v, '@'))
            {
                Event e {};
                e.kind = Event::Adc;
                e.code = int (ch);
                e.velocity = int (val);
                e.at = std::atof (at + 1);
                o.events.push_back (std::move (e));
            }
            else o.adc.push_back ({ int (ch), int (val) });
        }
        else if ((a == "--trace-io" || a == "--trace-mem") && (v = next()))
        {
            Range r;
            if (! parseRange (v, r)) return false;
            (a == "--trace-io" ? o.traceIo : o.traceMem).push_back (r);
        }
        else if ((a == "--press" || a == "--switch" || a == "--note" || a == "--midi" || a == "--syx") && (v = next()))
        {
            Event e {};
            std::string what;
            if (! splitTimed (v, what, e.at, e.duration)) { std::fprintf (stderr, "error: %s needs @TIME\n", a.c_str()); return false; }
            if (a == "--press")
            {
                e.kind = Event::Switch;
                e.code = machine::switchCode (what);
                if (e.code < 0) { std::fprintf (stderr, "error: unknown switch '%s'\n", what.c_str()); return false; }
            }
            else if (a == "--switch") { e.kind = Event::Switch; e.code = int (std::strtol (what.c_str(), nullptr, 16)); }
            else if (a == "--note")
            {
                e.kind = Event::Note;
                if (std::sscanf (what.c_str(), "%d:%d", &e.code, &e.velocity) < 1) return false;
            }
            else if (a == "--midi")
            {
                e.kind = Event::Midi;
                for (std::size_t k = 0; k + 1 < what.size(); k += 2)
                    e.bytes.push_back (std::uint8_t (std::strtol (what.substr (k, 2).c_str(), nullptr, 16)));
            }
            else
            {
                e.kind = Event::Syx;
                if (! readFile (what, e.bytes)) { std::fprintf (stderr, "error: cannot read %s\n", what.c_str()); return false; }
            }
            o.events.push_back (std::move (e));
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

void printLcd (const machine::Hd44780& lcd, double seconds)
{
    std::printf ("[%8.3f s] +----------------------------------------+ %s\n", seconds, lcd.displayOn() ? "" : "(display off)");
    for (int r = 0; r < machine::Hd44780::kRows; ++r)
        std::printf ("             |%s|\n", lcd.rowText (r).c_str());
    std::printf ("             +----------------------------------------+\n");
    std::string special;
    for (int r = 0; r < machine::Hd44780::kRows; ++r)
        for (int c = 0; c < machine::Hd44780::kColumns; ++c)
            if (const auto ch = lcd.charAt (r, c); ch < 0x20 || ch >= 0x7F)
            {
                char b[24];
                std::snprintf (b, sizeof b, " r%dc%02d=%02X", r, c, ch);
                special += b;
            }
    if (! special.empty()) std::printf ("             special:%s\n", special.c_str());
}

bool runMachine (const Options& o, TraceMachine& m)
{
    m.traceIo = o.traceIo;
    m.traceMem = o.traceMem;
    auto& mm = m.machine();
    for (auto [ch, val] : o.adc) mm.setAdc (ch, std::uint8_t (val));

    if (! o.ramIn.empty())
    {
        std::vector<std::uint8_t> ram;
        if (! readFile (o.ramIn, ram) || ram.size() != mm.ram().size())
        { std::fprintf (stderr, "error: %s must be a 64 KiB RAM image\n", o.ramIn.c_str()); return false; }
        mm.ram() = ram;
        mm.reset();
    }

    for (const auto& e : o.events)
    {
        const auto t0 = secondsToClocks (e.at), t1 = secondsToClocks (e.at + e.duration);
        switch (e.kind)
        {
            case Event::Switch:
                m.schedule (t0, [c = e.code] (machine::M1Machine& x) { x.setSwitch (c, true); });
                m.schedule (t1, [c = e.code] (machine::M1Machine& x) { x.setSwitch (c, false); });
                break;
            case Event::Note:
                m.schedule (t0, [n = e.code, v = e.velocity] (machine::M1Machine& x) { x.keyboard().keyDown (n, v); });
                m.schedule (t1, [n = e.code] (machine::M1Machine& x) { x.keyboard().keyUp (n); });
                break;
            case Event::Adc:
                m.schedule (t0, [c = e.code, v = e.velocity] (machine::M1Machine& x) { x.setAdc (c, std::uint8_t (v)); });
                break;
            case Event::Midi:
            case Event::Syx:
                m.scheduleMidi (t0, e.bytes);
                break;
        }
    }

    if (o.lcdChanges)
    {
        auto last = std::make_shared<std::string>();
        m.sliceClocks = 80000;    // 10 ms
        m.onSlice = [last] (TraceMachine& t)
        {
            const auto& lcd = t.machine().lcd();
            const std::string now = lcd.rowText (0) + lcd.rowText (1);
            if (now != *last) { *last = now; printLcd (lcd, double (t.clock()) / kClock); }
        };
    }

    m.run (o.clocks);

    if (o.lcd) printLcd (mm.lcd(), double (m.clock()) / kClock);
    if (! o.ramOut.empty())
    {
        std::FILE* f = std::fopen (o.ramOut.c_str(), "wb");
        if (! f) { std::fprintf (stderr, "error: cannot write %s\n", o.ramOut.c_str()); return false; }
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

int cmdRun (const FirmwareImage& fw, const Options& o)
{
    TraceMachine m (fw);
    m.instrument = false;
    if (! runMachine (o, m)) return 1;
    if (! m.midiOut.empty())
    {
        std::printf ("MIDI OUT (%zu bytes):", m.midiOut.size());
        for (std::size_t i = 0; i < m.midiOut.size() && i < 64; ++i) std::printf (" %02X", m.midiOut[i]);
        std::printf ("\n");
    }
    std::printf ("LEDs: %04X\n", m.machine().leds());
    return 0;
}

int cmdFactoryReset (const FirmwareImage& fw, const Options& o)
{
    std::vector<std::uint8_t> syx;
    if (o.positional.empty() || ! readFile (o.positional[0], syx))
    { std::fprintf (stderr, "error: factory-reset needs a readable SysEx file\n"); return 2; }

    machine::M1Machine m (fw);
    std::string error;
    if (! machine::factoryReset (m, syx, error)) { std::fprintf (stderr, "error: %s\n", error.c_str()); return 1; }
    printLcd (m.lcd(), double (m.clock()) / kClock);
    if (! o.ramOut.empty())
    {
        std::FILE* f = std::fopen (o.ramOut.c_str(), "wb");
        if (! f) { std::fprintf (stderr, "error: cannot write %s\n", o.ramOut.c_str()); return 1; }
        std::fwrite (m.ram().data(), 1, m.ram().size(), f);
        std::fclose (f);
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
    if (o.branding && o.command != "dump" && o.command != "analyze" && o.command != "xref" && o.command != "disasm")
        fw.applyBranding();

    if (o.command == "info")    return cmdInfo (fw);
    if (o.command == "dump")    return cmdDump (fw, o);
    if (o.command == "disasm")  return cmdDisasm (fw, o);
    if (o.command == "run")     return cmdRun (fw, o);
    if (o.command == "boot")    return cmdBoot (fw, o);
    if (o.command == "factory-reset") return cmdFactoryReset (fw, o);
    if (o.command == "analyze") return cmdAnalyze (fw, o);
    if (o.command == "xref")    return cmdXref (fw, o);
    usage();
    return 2;
}
