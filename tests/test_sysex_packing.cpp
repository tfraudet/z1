// SPDX-License-Identifier: MIT
#include <catch2/catch_test_macros.hpp>

#include "rom/SysexPacking.h"

#include <random>

using namespace za0;

TEST_CASE ("Packing of a partial group (design doc vector)", "[sysex]")
{
    const std::vector<std::uint8_t> raw { 0x80, 0x01, 0x82 };
    const std::vector<std::uint8_t> expected { 0x05, 0x00, 0x01, 0x02 };
    CHECK (sysex::pack (raw) == expected);

    std::vector<std::uint8_t> back;
    REQUIRE (sysex::unpack (expected, back));
    CHECK (back == raw);
}

TEST_CASE ("Bank sizes", "[sysex]")
{
    CHECK (sysex::packedSize (143) == 164);              // one program
    CHECK (sysex::packedSize (100 * 143) == 16343);      // 100-program bank
    CHECK (sysex::pack (std::vector<std::uint8_t> (14300, 0xFF)).size() == 16343);
}

TEST_CASE ("Round trip on random data, all group boundaries", "[sysex]")
{
    std::mt19937 rng (1234);
    for (std::size_t n = 0; n < 64; ++n)
    {
        std::vector<std::uint8_t> raw (n);
        for (auto& b : raw) b = static_cast<std::uint8_t> (rng());

        const auto packed = sysex::pack (raw);
        CHECK (packed.size() == sysex::packedSize (n));
        for (auto b : packed) CHECK ((b & 0x80) == 0);

        std::vector<std::uint8_t> back;
        REQUIRE (sysex::unpack (packed, back));
        CHECK (back == raw);
    }
}

TEST_CASE ("Malformed packed data is rejected", "[sysex]")
{
    std::vector<std::uint8_t> back;
    CHECK_FALSE (sysex::unpack ({ 0x00, 0x80 }, back));
    CHECK_FALSE (sysex::unpack ({ 0x81, 0x00 }, back));
}
