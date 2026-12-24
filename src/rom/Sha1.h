// SPDX-License-Identifier: MIT
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>

namespace za0 {

/// Minimal SHA-1 implementation (FIPS 180-4), used only to identify ROM dumps.
class Sha1
{
public:
    using Digest = std::array<std::uint8_t, 20>;

    Sha1();
    void update (const void* data, std::size_t size);
    Digest finish();

    static Digest of (const void* data, std::size_t size);
    static std::string toHex (const Digest& d);

private:
    void processBlock (const std::uint8_t* block);

    std::array<std::uint32_t, 5> h_ {};
    std::array<std::uint8_t, 64> buffer_ {};
    std::size_t bufferLen_ = 0;
    std::uint64_t totalBytes_ = 0;
};

} // namespace za0
