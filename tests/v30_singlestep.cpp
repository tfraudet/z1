// SPDX-License-Identifier: MIT
//
// Runs the SingleStepTests V20 suite (https://github.com/SingleStepTests/v20)
// against the V30 core. Registers and memory are compared after one instruction.
// Undefined flags are masked using metadata.json.
//
// usage: v30_singlestep <v1_native dir> [opcode ...]   e.g.  v30_singlestep dir 00 0F10 F6
#include "cpu/V30.h"

#include <nlohmann/json.hpp>
#include <zlib.h>

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace fs = std::filesystem;
using json = nlohmann::json;
using za0::cpu::V30;

namespace {

class TestBus final : public za0::cpu::Bus
{
public:
    std::vector<std::uint8_t> ram = std::vector<std::uint8_t> (1 << 20, 0);
    std::set<std::uint32_t> written;
    bool vectorZeroRead = false;

    std::uint8_t memRead8 (std::uint32_t a) override
    {
        a &= 0xFFFFF;
        if (a < 4) vectorZeroRead = true;
        return ram[a];
    }
    void memWrite8 (std::uint32_t a, std::uint8_t v) override
    {
        a &= 0xFFFFF;
        ram[a] = v;
        written.insert (a);
    }
    std::uint8_t ioRead8 (std::uint16_t) override { return 0xFF; }
    void ioWrite8 (std::uint16_t, std::uint8_t) override {}
};

bool readGz (const fs::path& p, std::string& out)
{
    gzFile f = gzopen (p.string().c_str(), "rb");
    if (! f) return false;
    char buf[1 << 16];
    int n;
    out.clear();
    while ((n = gzread (f, buf, sizeof buf)) > 0)
        out.append (buf, std::size_t (n));
    gzclose (f);
    return n == 0;
}

const char* kRegNames[] = { "ax", "cx", "dx", "bx", "sp", "bp", "si", "di" };
const char* kSegNames[] = { "es", "cs", "ss", "ds" };

bool isPrefix (std::uint8_t b)
{
    switch (b)
    {
        case 0x26: case 0x2E: case 0x36: case 0x3E:
        case 0xF0: case 0xF1: case 0xF2: case 0xF3: case 0x64: case 0x65: return true;
        default: return false;
    }
}

/// Returns the undefined-flags mask (1 = compare) and whether the form is tested at all.
std::uint16_t flagsMask (const json& meta, const std::string& key, const std::vector<std::uint8_t>& bytes, bool& skip)
{
    skip = false;
    const auto& ops = meta["opcodes"];
    if (! ops.contains (key))
        return 0xFFFF;

    const json* entry = &ops[key];
    if (entry->contains ("reg"))
    {
        std::size_t i = 0;
        while (i < bytes.size() && isPrefix (bytes[i])) ++i;
        i += key.size() == 4 ? 2 : 1;
        if (i < bytes.size())
        {
            const auto reg = std::to_string ((bytes[i] >> 3) & 7);
            if ((*entry)["reg"].contains (reg))
                entry = &(*entry)["reg"][reg];
        }
    }

    const auto status = entry->value ("status", std::string ("normal"));
    if (status == "undefined" || status == "invalid")
        skip = true;

    return entry->contains ("flags-mask") ? std::uint16_t ((*entry)["flags-mask"].get<int>()) : 0xFFFF;
}

struct Result
{
    int pass = 0, fail = 0, skipped = 0;
    std::string firstFailure;
};

Result runFile (const fs::path& file, const std::string& key, const json& meta)
{
    Result res;
    std::string text;
    if (! readGz (file, text))
    {
        res.firstFailure = "cannot read " + file.string();
        res.fail = 1;
        return res;
    }

    const auto tests = json::parse (text);
    TestBus bus;
    V30 cpu (bus);

    for (const auto& t : tests)
    {
        const auto bytes = t["bytes"].get<std::vector<std::uint8_t>>();
        bool skip = false;
        const auto mask = flagsMask (meta, key, bytes, skip);
        if (skip) { ++res.skipped; continue; }

        const auto& ini = t["initial"];
        const auto& fin = t["final"];

        // Load the initial state.
        for (const auto& e : ini["ram"])
            bus.ram[e[0].get<std::uint32_t>()] = e[1].get<std::uint8_t>();
        bus.written.clear();
        bus.vectorZeroRead = false;

        cpu.reset();
        const auto& r = ini["regs"];
        for (int i = 0; i < 8; ++i) cpu.setReg (i, r[kRegNames[i]].get<std::uint16_t>());
        for (int i = 0; i < 4; ++i) cpu.setSeg (i, r[kSegNames[i]].get<std::uint16_t>());
        cpu.setIp (r["ip"].get<std::uint16_t>());
        cpu.setFlags (r["flags"].get<std::uint16_t>());

        cpu.step();

        // Compare.
        std::string err;
        auto expectReg = [&] (const char* name, std::uint16_t got, std::uint16_t m = 0xFFFF)
        {
            const auto& fr = fin["regs"];
            const std::uint16_t want = fr.contains (name) ? fr[name].get<std::uint16_t>() : r[name].get<std::uint16_t>();
            if ((got & m) != (want & m) && err.empty())
            {
                char buf[128];
                std::snprintf (buf, sizeof buf, "%s=%04X expected %04X", name, got & m, want & m);
                err = buf;
            }
        };

        for (int i = 0; i < 8; ++i) expectReg (kRegNames[i], cpu.reg (i));
        for (int i = 0; i < 4; ++i) expectReg (kSegNames[i], cpu.seg (i));
        expectReg ("ip", cpu.ip());
        expectReg ("flags", cpu.flags(), mask);

        // Memory: every final value must match. When a divide exception pushed the
        // flags word on the stack, its undefined bits are masked.
        std::map<std::uint32_t, std::uint8_t> expected;
        for (const auto& e : fin["ram"])
            expected[e[0].get<std::uint32_t>()] = e[1].get<std::uint8_t>();

        std::uint32_t flagsLo = 0xFFFFFFFF;
        if (bus.vectorZeroRead)
        {
            const std::uint32_t ss = cpu.seg (V30::SS);
            flagsLo = ((ss << 4) + std::uint16_t (cpu.reg (V30::SP) + 4)) & 0xFFFFF;
        }

        for (const auto& [addr, want] : expected)
        {
            std::uint8_t m8 = 0xFF;
            if (addr == flagsLo) m8 = std::uint8_t (mask);
            if (addr == ((flagsLo + 1) & 0xFFFFF)) m8 = std::uint8_t (mask >> 8);
            if ((bus.ram[addr] & m8) != (want & m8) && err.empty())
            {
                char buf[128];
                std::snprintf (buf, sizeof buf, "mem[%05X]=%02X expected %02X", addr, bus.ram[addr], want);
                err = buf;
            }
        }

        // No spurious writes: anything written but not listed must hold its initial value.
        if (err.empty())
        {
            std::map<std::uint32_t, std::uint8_t> initial;
            for (const auto& e : ini["ram"])
                initial[e[0].get<std::uint32_t>()] = e[1].get<std::uint8_t>();
            for (auto a : bus.written)
            {
                if (expected.count (a)) continue;
                const auto it = initial.find (a);
                const std::uint8_t before = it != initial.end() ? it->second : 0;
                if (bus.ram[a] != before)
                {
                    char buf[128];
                    std::snprintf (buf, sizeof buf, "unexpected write mem[%05X]=%02X", a, bus.ram[a]);
                    err = buf;
                    break;
                }
            }
        }

        if (err.empty()) ++res.pass;
        else
        {
            if (res.fail == 0)
                res.firstFailure = "#" + std::to_string (t["idx"].get<int>()) + " \"" + t["name"].get<std::string>() + "\": " + err;
            ++res.fail;
        }

        // Clean the RAM for the next test.
        for (const auto& e : ini["ram"]) bus.ram[e[0].get<std::uint32_t>()] = 0;
        for (auto a : bus.written) bus.ram[a] = 0;
    }
    return res;
}

} // namespace

int main (int argc, char** argv)
{
    if (argc < 2)
    {
        std::fprintf (stderr, "usage: %s <v1_native dir> [opcode ...]\n", argv[0]);
        return 2;
    }

    const fs::path dir = argv[1];
    std::set<std::string> only;
    for (int i = 2; i < argc; ++i)
    {
        std::string s = argv[i];
        std::transform (s.begin(), s.end(), s.begin(), ::toupper);
        only.insert (s);
    }

    // Not emulated: 8080 emulation mode.
    const std::set<std::string> unsupported { "0FFF" };

    std::string metaText;
    {
        std::FILE* f = std::fopen ((dir / "metadata.json").string().c_str(), "rb");
        if (! f) { std::fprintf (stderr, "metadata.json not found in %s\n", argv[1]); return 2; }
        char buf[1 << 16];
        std::size_t n;
        while ((n = std::fread (buf, 1, sizeof buf, f)) > 0) metaText.append (buf, n);
        std::fclose (f);
    }
    const auto meta = json::parse (metaText);

    std::vector<fs::path> files;
    for (const auto& e : fs::directory_iterator (dir))
        if (e.path().extension() == ".gz")
            files.push_back (e.path());
    std::sort (files.begin(), files.end());

    int totalPass = 0, totalFail = 0, failedFiles = 0;
    for (const auto& f : files)
    {
        std::string stem = f.stem().stem().string();    // "0F10.json.gz" -> "0F10" or "F6.6"
        std::string key = stem.substr (0, stem.find ('.'));
        std::transform (key.begin(), key.end(), key.begin(), ::toupper);
        if (! only.empty() && ! only.count (key) && ! only.count (stem)) continue;
        if (unsupported.count (key)) { std::printf ("%-8s skipped (unsupported)\n", stem.c_str()); continue; }

        const auto r = runFile (f, key, meta);
        totalPass += r.pass;
        totalFail += r.fail;
        if (r.fail)
        {
            ++failedFiles;
            std::printf ("%-8s FAIL %5d/%5d  %s\n", stem.c_str(), r.fail, r.pass + r.fail, r.firstFailure.c_str());
        }
        else if (! only.empty())
            std::printf ("%-8s ok   %5d (skipped %d)\n", stem.c_str(), r.pass, r.skipped);
        std::fflush (stdout);
    }

    std::printf ("\n%d passed, %d failed (%d files with failures)\n", totalPass, totalFail, failedFiles);
    return totalFail == 0 ? 0 : 1;
}
