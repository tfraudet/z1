// SPDX-License-Identifier: MIT
#include "rom/RomSet.h"

#include "rom/Sha1.h"

#include <algorithm>
#include <cstring>
#include <fstream>
#include <iterator>

namespace za0 {

const FirmwareInfo kFirmwareRev19 {
    "Firmware rev 19",
    "rev19-ic23-880219.bin",
    "rev19-ic32-880319.bin",
    "8df016ae172904eb94bc782a054bd783878c6f75",
    "2b96e054a08bf1091310d9367e35fbcf52003a80",
};

bool readFile (const std::string& path, std::vector<std::uint8_t>& out)
{
    std::ifstream in (path, std::ios::binary);
    if (! in)
        return false;
    out.assign (std::istreambuf_iterator<char> (in), std::istreambuf_iterator<char>());
    return true;
}

FirmwareImage FirmwareImage::fromHalves (const std::vector<std::uint8_t>& low,
                                         const std::vector<std::uint8_t>& high)
{
    FirmwareImage img;
    if (low.size() != kSize / 2 || high.size() != kSize / 2)
        return img;

    img.data_.resize (kSize);
    for (std::size_t i = 0; i < kSize / 2; ++i)
    {
        img.data_[i * 2]     = low[i];
        img.data_[i * 2 + 1] = high[i];
    }
    return img;
}

FirmwareImage FirmwareImage::load (const std::string& directory, const FirmwareInfo& info, std::string& error)
{
    auto join = [&] (const char* f) { return directory.empty() ? std::string (f) : directory + "/" + f; };

    std::vector<std::uint8_t> low, high;
    if (! readFile (join (info.lowFile), low))   { error = std::string ("Missing ROM: ") + info.lowFile;  return {}; }
    if (! readFile (join (info.highFile), high)) { error = std::string ("Missing ROM: ") + info.highFile; return {}; }

    if (Sha1::toHex (Sha1::of (low.data(), low.size())) != info.lowSha1)
        { error = std::string ("SHA-1 mismatch: ") + info.lowFile;  return {}; }
    if (Sha1::toHex (Sha1::of (high.data(), high.size())) != info.highSha1)
        { error = std::string ("SHA-1 mismatch: ") + info.highFile; return {}; }

    auto img = fromHalves (low, high);
    if (! img.isValid())
        error = "Unexpected ROM size";
    return img;
}

int FirmwareImage::applyBranding()
{
    // Same-length replacements only, so that no code or table offsets move.
    struct Patch { const char* from; const char* to; };
    static const Patch patches[] = {
        { " KORG  Music Workstation  M1", "      Music Workstation  ZA0" },
    };

    int count = 0;
    for (const auto& p : patches)
    {
        const auto len = std::strlen (p.from);
        auto it = std::search (data_.begin(), data_.end(), p.from, p.from + len);
        while (it != data_.end())
        {
            std::memcpy (&*it, p.to, len);
            ++count;
            it = std::search (it + static_cast<std::ptrdiff_t> (len), data_.end(), p.from, p.from + len);
        }
    }
    return count;
}

} // namespace za0
