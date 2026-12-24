// SPDX-License-Identifier: MIT
#include <catch2/catch_test_macros.hpp>

#include "rom/Sha1.h"

#include <string>

using za0::Sha1;

TEST_CASE ("SHA-1 known vectors", "[sha1]")
{
    auto h = [] (const std::string& s) { return Sha1::toHex (Sha1::of (s.data(), s.size())); };

    CHECK (h ("") == "da39a3ee5e6b4b0d3255bfef95601890afd80709");
    CHECK (h ("abc") == "a9993e364706816aba3e25717850c26c9cd0d89d");
    CHECK (h ("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq")
           == "84983e441c3bd26ebaae4aa1f95129e5e54670f1");
    CHECK (h (std::string (1000000, 'a')) == "34aa973cd4c4daa4f61eeb2bdbad27316534016f");
}
