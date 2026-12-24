// SPDX-License-Identifier: MIT
#include "rom/SysexPacking.h"

namespace za0::sysex {

std::vector<std::uint8_t> pack (const std::vector<std::uint8_t>& raw)
{
    std::vector<std::uint8_t> out;
    out.reserve (packedSize (raw.size()));

    for (std::size_t g = 0; g < raw.size(); g += 7)
    {
        const std::size_t n = std::min<std::size_t> (7, raw.size() - g);
        std::uint8_t prefix = 0;
        for (std::size_t i = 0; i < n; ++i)
            prefix = std::uint8_t (prefix | ((raw[g + i] >> 7) << i));

        out.push_back (prefix);
        for (std::size_t i = 0; i < n; ++i)
            out.push_back (raw[g + i] & 0x7F);
    }
    return out;
}

bool unpack (const std::vector<std::uint8_t>& packed, std::vector<std::uint8_t>& raw)
{
    raw.clear();
    raw.reserve (packed.size());

    for (std::size_t g = 0; g < packed.size(); g += 8)
    {
        const std::uint8_t prefix = packed[g];
        if (prefix & 0x80)
            return false;

        const std::size_t n = std::min<std::size_t> (7, packed.size() - g - 1);
        for (std::size_t i = 0; i < n; ++i)
        {
            const std::uint8_t b = packed[g + 1 + i];
            if (b & 0x80)
                return false;
            raw.push_back (std::uint8_t (b | (((prefix >> i) & 1) << 7)));
        }
    }
    return true;
}

} // namespace za0::sysex
