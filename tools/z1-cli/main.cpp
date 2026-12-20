// SPDX-License-Identifier: MIT
// z1-cli: headless runner for reverse engineering and tests.
// Phase 0: ROM identification. Boot, I/O tracing and rendering come in later phases.
#include "rom/RomSet.h"
#include "rom/Sha1.h"

#include <cstdio>
#include <cstring>
#include <string>

static void usage()
{
    std::puts ("usage: z1-cli --roms <dir> [--info] [--dump-image <file>]");
}

int main (int argc, char** argv)
{
    std::string romDir, dumpPath;
    bool info = false;

    for (int i = 1; i < argc; ++i)
    {
        if (! std::strcmp (argv[i], "--roms") && i + 1 < argc)            romDir = argv[++i];
        else if (! std::strcmp (argv[i], "--info"))                      info = true;
        else if (! std::strcmp (argv[i], "--dump-image") && i + 1 < argc) dumpPath = argv[++i];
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
