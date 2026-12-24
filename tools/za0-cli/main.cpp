// SPDX-License-Identifier: MIT
//
// za0-cli: headless tool for reverse engineering and tests.
//
//   za0-cli info     --roms DIR
//   za0-cli dump     --roms DIR FILE                       interleaved 128 KiB image
//   za0-cli disasm   --roms DIR SEG:OFF [COUNT]            linear disassembly
//   za0-cli run      --roms DIR [options]                  run the machine, show the LCD
//   za0-cli boot     --roms DIR [options]                  run instrumented, report I/O
//   za0-cli factory-reset --roms DIR SYX --ram-out FILE    load factory data through the panel
//   za0-cli analyze  --roms DIR [options] [--out FILE]     recursive listing with symbols
//   za0-cli xref     --roms DIR [options] TARGET...        who calls / reads / writes TARGET
//   za0-cli render   --roms DIR [options] --out FILE.wav   audio through the sound chip model
//   za0-cli compare  --roms DIR --ram-in FACTORY.ram --ref FILE.wav --prog NN [--csv FILE] [--out ZA0.wav]
//                   compare a recording of program NN with ZA0 playing it (see Compare.h)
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
#include "Compare.h"
#include "TraceMachine.h"

#include "cpu/V30Disasm.h"
#include "machine/FactoryReset.h"
#include "machine/Panel.h"
#include "rom/PcmRom.h"
#include "rom/RomSet.h"
#include "rom/Sha1.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cmath>
#include <cstring>
#include <memory>
#include <fstream>
#include <string>
#include <set>
#include <map>
#include <tuple>
#include <array>
#include <vector>

using namespace za0;
using namespace za0::tools;

namespace {

void usage()
{
    std::puts ("usage: za0-cli <info|dump|disasm|run|boot|soundlog|curves|render|compare|factory-reset|analyze|xref> --roms DIR [options]\n"
               "  dump FILE | disasm SEG:OFF [COUNT] | factory-reset SYX | xref TARGET...\n"
               "options: --seconds S --clocks N --press NAME@T[+D] --switch CODE@T[+D] --note N[:V]@T[+D]\n"
               "         --midi HEX@T --syx FILE@T --adc CH=VAL --ram-in FILE --ram-out FILE --lcd --lcd-changes\n"
               "         --no-branding --trace-io RANGE --trace-mem RANGE --symbols FILE --out FILE\n"
               "soundlog/curves: --from T --voice N --summary --env-hold S --svg FILE (curves: --out FILE.csv)\n"
               "render: --out FILE.wav [--from T] [--buses | --outputs]   (needs the PCM ROMs ic36-ic43 and ic20, ic26 or ic30)\n"
               "compare: --ram-in FACTORY.ram --ref FILE.wav --prog NN [--csv FILE] [--out ZA0.wav]");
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
    std::string command, romDir, symbolsPath, outPath, ramIn, ramOut, svgPath;
    std::vector<std::string> positional;
    std::uint64_t clocks = 80'000'000;
    std::vector<Range> traceIo, traceMem;
    std::vector<Event> events;
    std::vector<std::pair<int, int>> adc;
    bool lcd = false, lcdChanges = false, branding = true;
    double logFrom = 0.0;          // soundlog: ignore writes before this time (s)
    bool summary = false;          // soundlog: per-register summary instead of the write list
    int voice = -1;                // soundlog: only this voice
    double envelopeHold = -1.0;    // soundlog: VDF2 voice-active flag stays 1 for this long (s) after a key-off write; <0 = always 0
    bool buses = false;            // render: write the four buses A-D instead of the stereo output
    bool outputs = false;          // render: write the four MDE outputs (1/L, 2/R, 3, 4)
    std::string refPath, csvPath;  // compare: reference recording, CSV report (appended)
    int program = -1;              // compare: program number 0-99 (internal bank)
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
        else if (a == "--from" && (v = next()))      o.logFrom = std::atof (v);
        else if (a == "--voice" && (v = next()))     o.voice = std::atoi (v);
        else if (a == "--summary")                   o.summary = true;
        else if (a == "--buses")                     o.buses = true;
        else if (a == "--outputs")                   o.outputs = true;
        else if (a == "--ref" && (v = next()))       o.refPath = v;
        else if (a == "--csv" && (v = next()))       o.csvPath = v;
        else if (a == "--prog" && (v = next()))      o.program = std::atoi (v);
        else if (a == "--svg" && (v = next()))       o.svgPath = v;
        else if (a == "--env-hold" && (v = next()))  o.envelopeHold = std::atof (v);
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

// --- soundlog ---------------------------------------------------------------------------------
// Decodes the sound chip port writes (doc/re/tg-registers.md):
//   VDF  0200-04FF: 16-bit registers written low byte at p, high byte at p+2; banks of 0x40
//        ports with one register per voice at a step of 4 (voice = (p & 3F) / 4).
//   TG   1000-11FF: banks of 0x80 ports, 8 ports per voice (voice = (p & 7F) / 8), multi-byte
//        values written low byte first at a step of 2. 1200+2v: key-on. 1220-13FF: globals.
//   MDE  0500-050E: 6 data bytes then the word address at 050C.
struct SoundWrite
{
    double t;
    std::uint32_t pc;
    std::string reg;
    int voice;
    std::uint64_t value;
    int bits;
};

const char* vdfName (int bank)
{
    switch (bank)
    {
        case 0x200: return "VDF1.ampSlope";   case 0x240: return "VDF1.amp";
        case 0x280: return "VDF1.cutSlope";   case 0x2C0: return "VDF1.cutoff";
        case 0x300: return "pan";
        case 0x400: return "VDF2.ampSlope";   case 0x440: return "VDF2.amp";
        case 0x480: return "VDF2.cutSlope";   case 0x4C0: return "VDF2.cutoff";
        default:    return nullptr;
    }
}

/// Runs the scenario of `o` and returns the decoded sound chip writes.
bool collectSoundLog (const FirmwareImage& fw, const Options& o, std::vector<SoundWrite>& log)
{
    TraceMachine m (fw);
    m.instrument = false;
    auto& mm = m.machine();

    std::array<std::uint8_t, 0x200> vdfLow {};
    std::array<std::uint8_t, 0x200> tgBytes {};
    std::array<std::uint8_t, 6> mdeData {};
    std::map<std::pair<std::string, int>, std::uint64_t> lastTg;
    mm.onSoundWrite = [&] (std::uint16_t port, std::uint8_t v)
    {
        const double t = double (mm.clock()) / kClock;
        const auto pc = mm.pc();
        char name[32];
        if (port >= 0x200 && port < 0x500)
        {
            if ((port & 2) == 0) { vdfLow[size_t ((port - 0x200) >> 1)] = v; return; }
            const int p = port - 2, bank = p & ~0x3F;
            const char* n = vdfName (bank);
            if (n == nullptr) { std::snprintf (name, sizeof name, "VDF.%03X", bank); n = name; }
            log.push_back ({ t, pc, n, (p & 0x3F) / 4, std::uint64_t (vdfLow[size_t ((p - 0x200) >> 1)] | (v << 8)), 16 });
        }
        else if (port >= 0x500 && port < 0x510)
        {
            if (port < 0x50C) { mdeData[size_t ((port - 0x500) >> 1)] = v; return; }
            if (port == 0x50C)
            {
                std::uint64_t word = 0;
                for (int i = 5; i >= 0; --i) word = (word << 8) | mdeData[size_t (i)];
                std::snprintf (name, sizeof name, "MDE.word[%03X]", v);
                log.push_back ({ t, pc, name, -1, word, 48 });
            }
            else
            {
                std::snprintf (name, sizeof name, "MDE.%03X", port);
                log.push_back ({ t, pc, name, -1, v, 8 });
            }
        }
        else if (port >= 0x1000 && port < 0x1200)
        {
            tgBytes[size_t ((port - 0x1000) >> 1)] = v;
            const int bank = port & ~0x7F, voice = (port & 0x7F) / 8, b = (port & 7) / 2;
            const auto byteAt = [&] (int k) { return std::uint64_t (tgBytes[size_t (((bank | (voice * 8)) - 0x1000) / 2 + k)]); };
            std::string n;
            std::uint64_t value = 0;
            int bits = 0;
            if (bank == 0x1000 && b == 1)      { n = "TG.1000+0"; value = byteAt (0) | (byteAt (1) << 8); bits = 16; }
            else if (bank == 0x1000 && b == 3) { n = "TG.pitch";  value = byteAt (2) | (byteAt (3) << 8); bits = 16; }
            else if (bank != 0x1000 && b == 3)
            {
                n = bank == 0x1080 ? "TG.start" : bank == 0x1100 ? "TG.loop" : "TG.end";
                value = byteAt (0) | (byteAt (1) << 8) | (byteAt (2) << 16) | (byteAt (3) << 24);
                bits = 32;
            }
            if (bits == 0) return;            // wait for the last byte of the value
            auto& last = lastTg[{ n, voice }];
            if (bits == 32 && last == value + 1) return;   // the firmware writes the last byte twice
            last = value + 1;
            log.push_back ({ t, pc, n, voice, value, bits });
        }
        else if (port >= 0x1200 && port < 0x1400)
        {
            if (port < 0x1220) log.push_back ({ t, pc, "TG.keyOn", (port - 0x1200) / 2, v, 8 });
            else
            {
                std::snprintf (name, sizeof name, "TG.%04X", port);
                log.push_back ({ t, pc, name, -1, v, 8 });
            }
        }
    };

    // Stand-in for the TG "sample still playing" flags (1200+2v bit 0), read by the voice
    // allocator: 1 from key-on until `envelopeHold` seconds later.
    std::array<double, 16> activeUntil {};
    if (o.envelopeHold >= 0.0)
    {
        auto previous = mm.onSoundWrite;
        mm.onSoundWrite = [&, previous] (std::uint16_t port, std::uint8_t v)
        {
            previous (port, v);
            if (port >= 0x1200 && port < 0x1220 && v == 1)
                activeUntil[size_t ((port - 0x1200) / 2)] = double (mm.clock()) / kClock + o.envelopeHold;
        };
        mm.onSoundRead = [&] (std::uint16_t port) -> std::uint8_t
        {
            if (port >= 0x1200 && port < 0x1220)
                return double (mm.clock()) / kClock < activeUntil[size_t ((port - 0x1200) / 2)] ? 1 : 0;
            return 0;
        };
    }

    return runMachine (o, m);
}

int cmdSoundLog (const FirmwareImage& fw, const Options& o)
{
    std::vector<SoundWrite> log;
    if (! collectSoundLog (fw, o, log)) return 1;

    auto keep = [&] (const SoundWrite& w) { return w.t >= o.logFrom && (o.voice < 0 || w.voice == o.voice); };

    if (! o.summary)
    {
        for (const auto& w : log)
        {
            if (! keep (w)) continue;
            std::printf ("%9.5f  %05X  %-15s %-4s = %0*llX\n", w.t, w.pc, w.reg.c_str(),
                         w.voice < 0 ? "" : ("v" + std::to_string (w.voice)).c_str(), w.bits / 4, (unsigned long long) w.value);
        }
        return 0;
    }

    // Summary: one line per (register, voice).
    struct Stat { int count = 0; std::uint64_t first = 0, last = 0, lo = ~0ull, hi = 0; double t0 = 0, t1 = 0; std::set<std::uint32_t> pcs; int bits = 8; };
    std::map<std::pair<std::string, int>, Stat> stats;
    for (const auto& w : log)
    {
        if (! keep (w) || w.reg.rfind ("MDE", 0) == 0) continue;
        auto& s = stats[{ w.reg, w.voice }];
        if (s.count++ == 0) { s.first = w.value; s.t0 = w.t; }
        s.last = w.value; s.t1 = w.t; s.bits = w.bits;
        s.lo = std::min (s.lo, w.value); s.hi = std::max (s.hi, w.value);
        s.pcs.insert (w.pc);
    }
    std::printf ("%-15s %-3s %6s %9s %9s %9s %9s  %-8s %-8s  writers\n", "register", "v", "count", "first", "last", "min", "max", "t0", "t1");
    for (const auto& [key, s] : stats)
    {
        std::printf ("%-15s %-3d %6d %9llX %9llX %9llX %9llX  %8.4f %8.4f ", key.first.c_str(), key.second, s.count,
                     (unsigned long long) s.first, (unsigned long long) s.last, (unsigned long long) s.lo, (unsigned long long) s.hi, s.t0, s.t1);
        for (auto pc : s.pcs) std::printf (" %05X", pc);
        std::printf ("\n");
    }
    return 0;
}

// --- curves -------------------------------------------------------------------------------------
// Rebuilds, per voice, the control curves computed by the firmware from the register writes:
//   pitch  (cents relative to the sample's original rate: TG.pitch 0x1000 = x1),
//   cutoff (VDF2.cutoff target, 0-1FFF, about 852 units per octave, H31),
//   amp    (VDF2.amp target, linear 0-1FFF, in dB re 1FFF).
// Writes a CSV (--out FILE.csv) and/or an SVG chart (--svg FILE.svg).
/// Writes 32-bit float WAV data (interleaved channels).
bool writeWav (const std::string& path, const std::vector<float>& interleaved, int channels, int rate)
{
    std::FILE* f = std::fopen (path.c_str(), "wb");
    if (! f) return false;
    const auto put32 = [f] (std::uint32_t v) { std::uint8_t b[4] { std::uint8_t (v), std::uint8_t (v >> 8), std::uint8_t (v >> 16), std::uint8_t (v >> 24) }; std::fwrite (b, 1, 4, f); };
    const auto put16 = [f] (std::uint16_t v) { std::uint8_t b[2] { std::uint8_t (v), std::uint8_t (v >> 8) }; std::fwrite (b, 1, 2, f); };
    const auto bytes = std::uint32_t (interleaved.size() * 4);
    std::fwrite ("RIFF", 1, 4, f); put32 (36 + bytes); std::fwrite ("WAVEfmt ", 1, 8, f);
    put32 (16); put16 (3); put16 (std::uint16_t (channels)); put32 (std::uint32_t (rate));
    put32 (std::uint32_t (rate * channels * 4)); put16 (std::uint16_t (channels * 4)); put16 (32);
    std::fwrite ("data", 1, 4, f); put32 (bytes);
    std::fwrite (interleaved.data(), 4, interleaved.size(), f);
    std::fclose (f);
    return true;
}

/// Renders the scenario through the sound chip model (needs the PCM ROMs) into a WAV file:
/// stereo mix, or the four buses A, B, C, D with --buses.
/// Runs the machine with the sound chips and collects the buses A-D and the MDE outputs 1-4
/// at the sound chip rate, from `o.logFrom` seconds.
bool renderAudio (const FirmwareImage& fw, const Options& o, std::array<std::vector<float>, 4>& buses,
                  std::array<std::vector<float>, 4>& outs)
{
    std::string error;
    auto pcm = PcmRom::load (o.romDir, error);
    if (! pcm.isValid()) pcm = PcmRom::load (o.romDir + "/korgm1p1", error);
    if (! pcm.isValid()) { std::fprintf (stderr, "error: %s\n", error.c_str()); return false; }

    TraceMachine m (fw);
    m.instrument = false;
    auto& mm = m.machine();
    mm.setSoundRoms (&pcm);

    using sound::SoundChips;
    const auto from = std::uint64_t (std::max (0.0, o.logFrom) * SoundChips::kSampleRate);
    std::uint64_t produced = 0;
    std::array<float, 256> chunk[SoundChips::kBuses] {}, outChunk[sound::Mde::kOutputs] {};
    m.runner = [&] (std::uint64_t clocks)
    {
        auto n = std::max<std::uint64_t> (1, (clocks + SoundChips::kClocksPerSample - 1) / SoundChips::kClocksPerSample);
        while (n > 0)
        {
            const int k = int (std::min<std::uint64_t> (n, chunk[0].size()));
            float* bus[SoundChips::kBuses] { chunk[0].data(), chunk[1].data(), chunk[2].data(), chunk[3].data() };
            float* out[sound::Mde::kOutputs] { outChunk[0].data(), outChunk[1].data(), outChunk[2].data(), outChunk[3].data() };
            mm.render (k, out, bus);
            for (int i = 0; i < k; ++i, ++produced)
                if (produced >= from)
                    for (int b = 0; b < SoundChips::kBuses; ++b)
                    {
                        buses[size_t (b)].push_back (chunk[b][size_t (i)]);
                        outs[size_t (b)].push_back (outChunk[b][size_t (i)]);
                    }
            n -= std::uint64_t (k);
        }
    };
    return runMachine (o, m);
}

int cmdRender (const FirmwareImage& fw, const Options& o)
{
    if (o.outPath.empty()) { std::fprintf (stderr, "error: render needs --out FILE.wav\n"); return 2; }
    using sound::SoundChips;
    std::array<std::vector<float>, SoundChips::kBuses> buses, outs;
    if (! renderAudio (fw, o, buses, outs)) return 1;

    const auto frames = buses[0].size();
    const int channels = (o.buses || o.outputs) ? 4 : 2;
    std::vector<float> data (frames * size_t (channels));
    for (size_t i = 0; i < frames; ++i)
        for (int c = 0; c < channels; ++c)
            data[i * size_t (channels) + size_t (c)] = (o.buses ? buses : outs)[size_t (c)][i];
    {
        // Reference level: the buses mixed without effects (A left, B right, C and D centre).
        double dry = 0;
        for (size_t i = 0; i < frames; ++i)
        {
            const double c = 0.70710678 * (buses[2][i] + buses[3][i]);
            const double l = buses[0][i] + c, r = buses[1][i] + c;
            dry += l * l + r * r;
        }
        if (frames > 0)
            std::printf ("dry bus mix rms %.1f dBFS\n", 10 * std::log10 (std::max (dry / double (2 * frames), 1e-18)));
    }

    float peak = 0;
    double sum = 0;
    for (float x : data) { peak = std::max (peak, std::fabs (x)); sum += double (x) * x; }
    const double rms = data.empty() ? 0.0 : std::sqrt (sum / double (data.size()));
    if (! writeWav (o.outPath, data, channels, SoundChips::kSampleRate))
    { std::fprintf (stderr, "error: cannot write %s\n", o.outPath.c_str()); return 1; }
    std::printf ("%s: %zu frames at %d Hz, %d channels, peak %.1f dBFS, rms %.1f dBFS\n", o.outPath.c_str(), frames,
                 SoundChips::kSampleRate, channels, 20 * std::log10 (std::max (peak, 1e-9f)), 20 * std::log10 (std::max (rms, 1e-9)));
    return 0;
}

int cmdCompare (const FirmwareImage& fw, const Options& o)
{
    if (o.refPath.empty() || o.ramIn.empty() || o.program < 0 || o.program > 99)
    { std::fprintf (stderr, "error: compare needs --ref FILE.wav, --ram-in FACTORY.ram and --prog 0-99\n"); return 2; }

    std::vector<float> ref;
    int refRate = 0;
    std::string error;
    if (! compare::readWav (o.refPath, ref, refRate, error)) { std::fprintf (stderr, "error: %s\n", error.c_str()); return 1; }
    const auto a = compare::analyse (ref, refRate);

    // ZA0 plays the program with the notes found in the recording (the most played ones),
    // ascending, overlapping and long enough for slow attacks, then its three main notes together.
    Options r = o;
    r.events.clear();
    const auto press = [&] (const std::string& name, double at)
    {
        Event e {};
        e.kind = Event::Switch; e.code = machine::switchCode (name); e.at = at; e.duration = 0.1;
        r.events.push_back (e);
    };
    const auto note = [&] (int n, double at, double dur)
    {
        Event e {};
        e.kind = Event::Note; e.code = std::clamp (n, 36, 96); e.velocity = 100; e.at = at; e.duration = dur;
        r.events.push_back (e);
    };
    press ("prog", 2.6);
    press (std::to_string (o.program / 10), 3.0);
    press (std::to_string (o.program % 10), 3.3);
    // The recording gives sounding pitches, the probe plays keys: measure how far the program
    // sounds from the key (octave settings, e.g. 16' programs one octave down) on a test note.
    int transpose = 0;
    {
        Options test = r;
        note (60, 4.0, 1.5);
        test.events = r.events;
        r.events.pop_back();
        test.clocks = secondsToClocks (6.0);
        test.logFrom = 4.0;
        std::array<std::vector<float>, sound::SoundChips::kBuses> tb, to;
        if (! renderAudio (fw, test, tb, to)) return 1;
        std::vector<float> mono (to[0].size());
        for (size_t i = 0; i < mono.size(); ++i) mono[i] = 0.5f * (to[0][i] + to[1][i]);
        const auto t60 = compare::analyse (mono, sound::SoundChips::kSampleRate);
        if (! t60.notes.empty()) transpose = int (std::lround (t60.medianNote)) - 60;
    }
    // Only octave settings are expected (a drum kit gives arbitrary values). A program with
    // layers in two octaves can be heard in either: both readings are tried, the closer kept.
    transpose = 12 * int (std::lround (transpose / 12.0));
    if (std::abs (transpose) > 24) transpose = 0;
    std::vector<int> candidates { 0 };
    if (transpose != 0) candidates.push_back (transpose);

    using sound::SoundChips;
    const auto base = r.events;
    std::vector<int> probe;
    std::array<std::vector<float>, SoundChips::kBuses> outs;
    compare::Analysis b;
    compare::Comparison c;
    bool first = true;
    for (const int shift : candidates)
    {
        r.events = base;
        std::vector<int> keys;
        for (const int n : a.notes) keys.push_back (std::clamp (n - shift, 36, 96));
        keys.erase (std::unique (keys.begin(), keys.end()), keys.end());
        if (keys.empty()) keys = { 48, 52, 55, 60, 64, 67, 72 };
        double t = 4.0;
        for (const int n : keys) { note (n, t, 1.4); t += 0.6; }
        for (size_t i = 0; i < std::min<size_t> (3, keys.size()); ++i) note (keys[i], t + 0.4, 1.6);
        r.clocks = secondsToClocks (t + 2.5);
        r.logFrom = 3.9;

        std::array<std::vector<float>, SoundChips::kBuses> rb, ro;
        if (! renderAudio (fw, r, rb, ro)) return 1;
        std::vector<float> za0 (ro[0].size());
        for (size_t i = 0; i < za0.size(); ++i) za0[i] = 0.5f * (ro[0][i] + ro[1][i]);
        const auto bb = compare::analyse (za0, SoundChips::kSampleRate);
        const auto cc = compare::compare (a, bb);
        if (first || cc.spectralDistanceDb < c.spectralDistanceDb)
        {
            b = bb; c = cc; probe = keys; outs = ro; transpose = shift;
        }
        first = false;
    }
    if (! o.outPath.empty())
    {
        std::vector<float> st (2 * outs[0].size());
        for (size_t i = 0; i < outs[0].size(); ++i) { st[2 * i] = outs[0][i]; st[2 * i + 1] = outs[1][i]; }
        writeWav (o.outPath, st, 2, SoundChips::kSampleRate);
    }

    std::printf ("program %02d  reference: %s\n", o.program, o.refPath.c_str());
    std::printf ("  keys played (program sounds %+d semitones from the key):", transpose);
    for (const int n : probe) std::printf (" %d", n);
    std::printf ("\n  %-10s %8s %8s %9s %8s %8s\n", "", "rms dB", "tuned fr", "register", "tune c", "tilt");
    std::printf ("  %-10s %8.1f %8d %9.1f %8.1f %8.2f   centroid %.0f Hz\n", "reference", a.rmsDb, a.tuningFrames,
                 a.medianNote, a.tuningCents, a.tiltDbPerOctave, a.centroidHz);
    std::printf ("  %-10s %8.1f %8d %9.1f %8.1f %8.2f   centroid %.0f Hz\n", "za0", b.rmsDb, b.tuningFrames,
                 b.medianNote, b.tuningCents, b.tiltDbPerOctave, b.centroidHz);
    std::printf ("  spectral envelope, ZA0 - reference (dB, 1/3 octaves from 63 Hz):");
    for (int i = 0; i < compare::Analysis::kBands; ++i)
    {
        const double e = c.envelope[size_t (i)];
        if (i % 6 == 0) std::printf ("\n    %5.0f Hz", compare::Analysis::bandCentre (i));
        if (std::isnan (e)) std::printf ("    .");
        else std::printf (" %+4.0f", e);
    }
    std::printf ("\n  spectral distance %.1f dB, tilt %+.2f dB/oct, centroid %+.2f oct, tuning %+.1f cents\n",
                 c.spectralDistanceDb, c.tiltDifference, c.centroidOctaves, c.tuningDifferenceCents);

    if (! o.csvPath.empty())
    {
        const bool header = ! std::ifstream (o.csvPath).good();
        std::ofstream csv (o.csvPath, std::ios::app);
        if (header) csv << "program,reference,transpose,pitched,ref_note,za0_note,ref_tuning,za0_tuning,ref_tilt,za0_tilt,ref_centroid,za0_centroid,spectral_distance,tilt_diff,centroid_oct,tuning_diff\n";
        char line[512];
        std::snprintf (line, sizeof (line), "%02d,\"%s\",%d,%d,%.2f,%.2f,%.1f,%.1f,%.2f,%.2f,%.0f,%.0f,%.2f,%.2f,%.3f,%.1f\n",
                       o.program, o.refPath.c_str(), transpose, a.pitched() ? 1 : 0, a.medianNote, b.medianNote, a.tuningCents, b.tuningCents,
                       a.tiltDbPerOctave, b.tiltDbPerOctave, a.centroidHz, b.centroidHz, c.spectralDistanceDb,
                       c.tiltDifference, c.centroidOctaves, c.tuningDifferenceCents);
        csv << line;
    }
    return 0;
}

int cmdCurves (const FirmwareImage& fw, const Options& o)
{
    std::vector<SoundWrite> log;
    if (! collectSoundLog (fw, o, log)) return 1;

    struct Point { double t, v; };
    std::map<int, std::array<std::vector<Point>, 3>> voices;     // voice -> pitch, cutoff, amp
    for (const auto& w : log)
    {
        if (w.t < o.logFrom || w.voice < 0 || (o.voice >= 0 && w.voice != o.voice)) continue;
        if (w.reg == "TG.pitch" && w.value > 0)
            voices[w.voice][0].push_back ({ w.t, 1200.0 * std::log2 (double (w.value) / 4096.0) });
        else if (w.reg == "VDF2.cutoff")
            voices[w.voice][1].push_back ({ w.t, double (w.value) });
        else if (w.reg == "VDF2.amp" && w.value < 0x8000)
            voices[w.voice][2].push_back ({ w.t, w.value > 0 ? 20.0 * std::log10 (double (w.value) / 8191.0) : -96.0 });
    }
    if (voices.empty()) { std::fprintf (stderr, "no voice activity\n"); return 1; }

    const char* names[3] = { "pitch_cents", "cutoff", "amp_db" };
    if (! o.outPath.empty())
    {
        std::FILE* f = std::fopen (o.outPath.c_str(), "w");
        if (! f) { std::fprintf (stderr, "error: cannot write %s\n", o.outPath.c_str()); return 1; }
        std::fprintf (f, "time,voice,curve,value\n");
        for (const auto& [v, curves] : voices)
            for (int c = 0; c < 3; ++c)
                for (const auto& p : curves[size_t (c)]) std::fprintf (f, "%.5f,%d,%s,%.3f\n", p.t, v, names[c], p.v);
        std::fclose (f);
    }

    if (! o.svgPath.empty())
    {
        double t0 = 1e9, t1 = 0;
        for (const auto& [v, curves] : voices)
            for (const auto& c : curves)
                for (const auto& p : c) { t0 = std::min (t0, p.t); t1 = std::max (t1, p.t); }
        t1 = std::max (t1, t0 + 0.01);

        const int W = 900, H = 220, left = 70, right = 20, top = 30;
        const char* titles[3] = { "Pitch (cents, TG.pitch re 0x1000)", "Cutoff (VDF2.cutoff, 0-1FFF)", "Amplitude (dB re 1FFF, VDF2.amp)" };
        const char* colours[] = { "#d62728", "#1f77b4", "#2ca02c", "#9467bd", "#ff7f0e", "#8c564b", "#e377c2", "#17becf" };
        std::FILE* f = std::fopen (o.svgPath.c_str(), "w");
        if (! f) { std::fprintf (stderr, "error: cannot write %s\n", o.svgPath.c_str()); return 1; }
        std::fprintf (f, "<svg xmlns='http://www.w3.org/2000/svg' width='%d' height='%d' font-family='sans-serif' font-size='11'>\n"
                         "<rect width='100%%' height='100%%' fill='white'/>\n", W, 3 * H + 30);
        for (int c = 0; c < 3; ++c)
        {
            double lo = 1e9, hi = -1e9;
            for (const auto& [v, curves] : voices)
                for (const auto& p : curves[size_t (c)]) { lo = std::min (lo, p.v); hi = std::max (hi, p.v); }
            if (lo > hi) { lo = 0; hi = 1; }
            if (hi - lo < 1e-6) { lo -= 1; hi += 1; }
            const int y0 = c * H + top, ph = H - 50, pw = W - left - right;
            auto X = [&] (double t) { return left + (t - t0) / (t1 - t0) * pw; };
            auto Y = [&] (double v) { return y0 + ph - (v - lo) / (hi - lo) * ph; };
            std::fprintf (f, "<text x='%d' y='%d' font-weight='bold'>%s</text>\n", left, y0 - 8, titles[c]);
            std::fprintf (f, "<rect x='%d' y='%d' width='%d' height='%d' fill='none' stroke='#999'/>\n", left, y0, pw, ph);
            for (int k = 0; k <= 4; ++k)
            {
                const double v = lo + (hi - lo) * k / 4.0;
                std::fprintf (f, "<text x='%d' y='%.1f' text-anchor='end'>%.0f</text>\n", left - 6, Y (v) + 4, v);
                const double t = t0 + (t1 - t0) * k / 4.0;
                std::fprintf (f, "<text x='%.1f' y='%d' text-anchor='middle'>%.2f s</text>\n", X (t), y0 + ph + 14, t);
            }
            for (const auto& [v, curves] : voices)
            {
                const auto& pts = curves[size_t (c)];
                if (pts.empty()) continue;
                std::fprintf (f, "<polyline fill='none' stroke='%s' stroke-width='1.5' points='", colours[v % 8]);
                for (size_t k = 0; k < pts.size(); ++k)
                {
                    if (k > 0) std::fprintf (f, "%.1f,%.1f ", X (pts[k].t), Y (pts[k - 1].v));    // step: the chip ramps between targets
                    std::fprintf (f, "%.1f,%.1f ", X (pts[k].t), Y (pts[k].v));
                }
                std::fprintf (f, "'/>\n");
                if (c == 0) std::fprintf (f, "<text x='%d' y='%d' fill='%s'>voice %d</text>\n", W - 80 - 60 * (v % 2), 14, colours[v % 8], v);
            }
        }
        std::fprintf (f, "</svg>\n");
        std::fclose (f);
    }

    for (const auto& [v, curves] : voices)
        std::printf ("voice %d: %zu pitch, %zu cutoff, %zu amp points\n", v, curves[0].size(), curves[1].size(), curves[2].size());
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
    if (o.command == "soundlog") return cmdSoundLog (fw, o);
    if (o.command == "curves")   return cmdCurves (fw, o);
    if (o.command == "render")   return cmdRender (fw, o);
    if (o.command == "compare")  return cmdCompare (fw, o);
    if (o.command == "analyze") return cmdAnalyze (fw, o);
    if (o.command == "xref")    return cmdXref (fw, o);
    usage();
    return 2;
}
