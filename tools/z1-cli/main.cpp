// SPDX-License-Identifier: MIT
// z1-cli: headless runner for reverse engineering and tests.
// Phase 0: ROM identification. Boot, I/O tracing and rendering come in later phases.
#include "rom/RomSet.h"
#include "rom/Sha1.h"
#include "cpu/V30Disasm.h"
#include "cpu/V50.h"

#include <map>
#include <vector>

#include <cstdio>
#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <string>

namespace {

/// Phase 1 smoke test: 64 KiB RAM at 00000, ROM at E0000, everything else open bus.
/// Logs the first accesses to unmapped memory and external I/O ports.
class TraceBus final : public z1::cpu::Bus
{
public:
    explicit TraceBus (const z1::FirmwareImage& fw) : fw_ (fw) {}

    std::uint8_t memRead8 (std::uint32_t a) override
    {
        if (a < 0x10000) return ram_[a];
        if (a >= z1::FirmwareImage::kBase) return fw_.readPhysical (a);
        note (memReads_, a, "mem read ");
        return 0xFF;
    }
    void memWrite8 (std::uint32_t a, std::uint8_t v) override
    {
        if (a < 0x10000) { ram_[a] = v; return; }
        note (memWrites_, a, "mem write", v);
    }
    std::uint8_t ioRead8 (std::uint16_t p) override { note (ioReads_, p, "io  read "); return openBus; }
    std::uint8_t openBus = 0xFF;
    void ioWrite8 (std::uint16_t p, std::uint8_t v) override { note (ioWrites_, p, "io  write", v); }

    std::uint32_t pc = 0;

    void summary() const
    {
        auto dump = [] (const char* what, const std::map<std::uint32_t, long>& m)
        {
            std::printf ("%s:", what);
            for (const auto& [a, n] : m) std::printf (" %05X(%ld)", a, n);
            std::printf ("\n");
        };
        dump ("io reads ", ioReads_);
        dump ("io writes", ioWrites_);
        dump ("mem reads (unmapped)", memReads_);
        dump ("mem writes (unmapped)", memWrites_);
    }

private:
    void note (std::map<std::uint32_t, long>& m, std::uint32_t a, const char* what, int v = -1)
    {
        if (m[a]++ == 0)
        {
            if (v >= 0) std::printf ("  [%05X] %s %05X <- %02X\n", pc, what, a, v);
            else        std::printf ("  [%05X] %s %05X\n", pc, what, a);
        }
    }

    const z1::FirmwareImage& fw_;
    std::vector<std::uint8_t> ram_ = std::vector<std::uint8_t> (0x10000, 0);
    std::map<std::uint32_t, long> ioReads_, ioWrites_, memReads_, memWrites_;
};

int bootTrace (const z1::FirmwareImage& fw, long long clocks, int openBus)
{
    TraceBus bus (fw);
    bus.openBus = std::uint8_t (openBus);
    z1::cpu::V50 v50 (bus);
    v50.reset();

    std::map<std::uint32_t, long> hot;   // execution profile by 256-byte page
    long long done = 0;
    while (done < clocks)
    {
        auto& c = v50.cpu();
        bus.pc = ((std::uint32_t (c.seg (z1::cpu::V30::CS)) << 4) + c.ip()) & 0xFFFFF;
        ++hot[bus.pc & 0xFFFF0];
        done += v50.run (1);
    }

    auto& c = v50.cpu();
    std::printf ("\nafter %lld clocks: CS:IP=%04X:%04X SP=%04X halted=%d IMR=%02X ISR=%02X IRR=%02X\n",
                 done, c.seg (1), c.ip(), c.reg (4), c.isHalted(), v50.icu().imr(), v50.icu().isr(), v50.icu().irr());
    bus.summary();

    std::vector<std::pair<long, std::uint32_t>> top;
    for (const auto& [a, n] : hot) top.push_back ({ n, a });
    std::sort (top.rbegin(), top.rend());
    std::printf ("hottest code (16-byte blocks):");
    for (std::size_t i = 0; i < top.size() && i < 8; ++i) std::printf (" %05X(%ld)", top[i].second, top[i].first);
    std::printf ("\n");
    return 0;
}

} // namespace

static void usage()
{
    std::puts ("usage: z1-cli --roms <dir> [--info] [--dump-image <file>] [--disasm SEG:OFF [count]] [--boot <cpu clocks> [--io-open-bus <byte>]]");
}

int main (int argc, char** argv)
{
    std::string romDir, dumpPath;
    long disSeg = -1, disOff = 0, disCount = 32;
    long long bootClocks = 0;
    int ioOpenBus = 0xFF;
    bool info = false;

    for (int i = 1; i < argc; ++i)
    {
        if (! std::strcmp (argv[i], "--roms") && i + 1 < argc)            romDir = argv[++i];
        else if (! std::strcmp (argv[i], "--info"))                      info = true;
        else if (! std::strcmp (argv[i], "--dump-image") && i + 1 < argc) dumpPath = argv[++i];
        else if (! std::strcmp (argv[i], "--boot") && i + 1 < argc)      bootClocks = std::strtoll (argv[++i], nullptr, 0);
        else if (! std::strcmp (argv[i], "--io-open-bus") && i + 1 < argc) ioOpenBus = int (std::strtol (argv[++i], nullptr, 0));
        else if (! std::strcmp (argv[i], "--disasm") && i + 1 < argc)
        {
            if (std::sscanf (argv[++i], "%lx:%lx", &disSeg, &disOff) != 2) { usage(); return 2; }
            if (i + 1 < argc && argv[i + 1][0] != '-') disCount = std::strtol (argv[++i], nullptr, 0);
        }
        else { usage(); return 2; }
    }

    if (romDir.empty()) { usage(); return 2; }

    std::string error;
    auto fw = z1::FirmwareImage::load (romDir, z1::kFirmwareRev19, error);
    if (! fw.isValid())
    {
        std::fprintf (stderr, "error: %s\n", error.c_str());
        return 1;
    }

    if (bootClocks > 0)
        return bootTrace (fw, bootClocks, ioOpenBus);

    if (disSeg >= 0)
    {
        auto read = [&] (std::uint32_t a) -> std::uint8_t { return a >= z1::FirmwareImage::kBase ? fw.readPhysical (a) : 0xFF; };
        auto ip = std::uint16_t (disOff);
        for (long n = 0; n < disCount; ++n)
        {
            const auto l = z1::cpu::disassemble (read, std::uint16_t (disSeg), ip);
            std::printf ("%04lX:%04X  ", disSeg, ip);
            for (int k = 0; k < 7; ++k)
                k < l.length ? std::printf ("%02X ", read (((std::uint32_t (disSeg) << 4) + std::uint16_t (ip + k)) & 0xFFFFF))
                             : std::printf ("   ");
            std::printf (" %s\n", l.text.c_str());
            ip = std::uint16_t (ip + l.length);
        }
        return 0;
    }

    if (info || dumpPath.empty())
    {
        const auto& b = fw.bytes();
        std::printf ("%s: %u bytes at %05X-%05X\n", z1::kFirmwareRev19.name, z1::FirmwareImage::kSize,
                     z1::FirmwareImage::kBase, z1::FirmwareImage::kBase + z1::FirmwareImage::kSize - 1);
        std::printf ("image sha1: %s\n", z1::Sha1::toHex (z1::Sha1::of (b.data(), b.size())).c_str());
        std::printf ("reset vector (FFFF0):");
        for (std::uint32_t a = 0xFFFF0; a < 0xFFFF5; ++a)
            std::printf (" %02X", fw.readPhysical (a));
        std::printf ("\n");
    }

    if (! dumpPath.empty())
    {
        // Raw, unpatched image for disassembly (Ghidra: x86 real mode, base E000:0000).
        if (auto* f = std::fopen (dumpPath.c_str(), "wb"))
        {
            std::fwrite (fw.bytes().data(), 1, fw.bytes().size(), f);
            std::fclose (f);
            std::printf ("wrote %s\n", dumpPath.c_str());
        }
        else
        {
            std::fprintf (stderr, "error: cannot write %s\n", dumpPath.c_str());
            return 1;
        }
    }
    return 0;
}
