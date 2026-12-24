// SPDX-License-Identifier: MIT
#include "rom/PcmRom.h"

#include "rom/RomSet.h"
#include "rom/Sha1.h"

#include <cctype>

namespace za0 {

namespace {

struct RomFile { const char* name; const char* sha1; std::size_t size; };

// IC20, IC26 and IC30 are the same 512 Kbit mask ROM: each DSP chip sees another window of
// it through A14/A15 (IC30: 0000-7FFF, IC26: 8000-BFFF, IC20: C000-FFFF). Any one of the
// three dumps gives the whole content.
constexpr const char* kMaskRomSha1 = "4759e8918961f080f2607d8213a789c7a81228d0";
constexpr RomFile kMaskRoms[3] {
    { "ic20.bin", kMaskRomSha1, 0x10000 },
    { "ic26.bin", kMaskRomSha1, 0x10000 },
    { "ic30.bin", kMaskRomSha1, 0x10000 },
};

// Low bytes (D0-D7) then high bytes (D8-D15) of blocks 0-3.
constexpr RomFile kPcmLow[4] {
    { "ic36.bin", "964fd245e46b4adf63b9b03b0490117b6df5e272", 0x80000 },
    { "ic37.bin", "aa339c0972662d38773cdb533ceb0feb30b62eda", 0x80000 },
    { "ic38.bin", "d2ecd6e7a8fdf6b52fc083628b92233a13db8198", 0x80000 },
    { "ic39.bin", "6cbbd8421f777f3d39644474daac2b15f9636810", 0x80000 },
};
constexpr RomFile kPcmHigh[4] {
    { "ic40.bin", "aa5a99ac697d673cf758eae323cbaeca0bb6f243", 0x80000 },
    { "ic41.bin", "6952b5b8c2a72c3a515444f1d1841dc27fadd62a", 0x80000 },
    { "ic42.bin", "9bda08cf5bddb733f203ed2f6622f18d9635d575", 0x80000 },
    { "ic43.bin", "bf87f16fa6af1a3076c19c12901b02cbefac3fce", 0x80000 },
};

std::string join (const std::string& dir, const std::string& file)
{
    return dir.empty() ? file : dir + "/" + file;
}

/// Reads `f` from `dir` (lower or upper case name) and checks its size and SHA-1.
bool readRom (const std::string& dir, const RomFile& f, std::vector<std::uint8_t>& out, std::string& error)
{
    std::string upper = f.name;
    for (auto& c : upper) c = char (std::toupper (static_cast<unsigned char> (c)));
    upper.replace (upper.size() - 4, 4, ".bin");

    if (! readFile (join (dir, f.name), out) && ! readFile (join (dir, upper), out))
    {
        error = std::string ("Missing PCM ROM: ") + f.name;
        return false;
    }
    if (out.size() != f.size || Sha1::toHex (Sha1::of (out.data(), out.size())) != f.sha1)
    {
        error = std::string ("SHA-1 mismatch: ") + f.name;
        return false;
    }
    return true;
}

/// Reads the first valid dump among ic20.bin, ic26.bin and ic30.bin.
bool readMaskRom (const std::string& dir, std::vector<std::uint8_t>& out, std::string& error)
{
    std::string mismatch;
    for (const auto& f : kMaskRoms)
    {
        std::string e;
        if (readRom (dir, f, out, e)) return true;
        if (mismatch.empty() && e.rfind ("SHA-1", 0) == 0) mismatch = e;
    }
    error = mismatch.empty() ? std::string ("Missing DSP mask ROM: ic20.bin (or ic26.bin, ic30.bin)") : mismatch;
    return false;
}

PcmRom loadFrom (const std::string& dir, std::string& error)
{
    std::vector<std::uint8_t> mask, low, high;
    if (! readMaskRom (dir, mask, error)) return {};

    std::vector<std::int16_t> words (PcmRom::kWords);
    for (std::size_t block = 0; block < 4; ++block)
    {
        if (! readRom (dir, kPcmLow[block], low, error) || ! readRom (dir, kPcmHigh[block], high, error))
            return {};
        auto* dst = words.data() + block * 0x80000;
        for (std::size_t i = 0; i < 0x80000; ++i)
            dst[i] = std::int16_t (std::uint16_t (low[i] | (high[i] << 8)));
    }
    return PcmRom::fromData (std::move (words), std::move (mask));
}

} // namespace

PcmRom PcmRom::fromData (std::vector<std::int16_t> words, std::vector<std::uint8_t> maskRom)
{
    PcmRom r;
    r.words_ = std::move (words);
    r.maskRom_ = std::move (maskRom);
    return r;
}

PcmRom PcmRom::load (const std::string& directory, std::string& error)
{
    auto rom = loadFrom (directory, error);
    if (rom.isValid()) return rom;

    std::string subError;
    auto sub = loadFrom (join (directory, "korgm1p1"), subError);
    if (sub.isValid()) { error.clear(); return sub; }
    return {};
}

} // namespace za0
