// SPDX-License-Identifier: MIT
#include <catch2/catch_test_macros.hpp>

#include "rom/RomSet.h"

#include <algorithm>
#include <cstring>
#include <fstream>

using namespace za0;

TEST_CASE ("Interleaving: low file = even bytes, high file = odd bytes", "[rom]")
{
    std::vector<std::uint8_t> lo (0x10000, 0x11), hi (0x10000, 0x22);
    lo[0] = 0xAA; hi[0] = 0xBB;
    auto img = FirmwareImage::fromHalves (lo, hi);
    REQUIRE (img.isValid());
    CHECK (img.readPhysical (0xE0000) == 0xAA);
    CHECK (img.readPhysical (0xE0001) == 0xBB);
    CHECK (img.readPhysical (0xFFFFE) == 0x11);
    CHECK (img.readPhysical (0xFFFFF) == 0x22);

    CHECK_FALSE (FirmwareImage::fromHalves ({ 1, 2 }, { 3, 4 }).isValid());
}

static bool romsAvailable()
{
    return std::ifstream (std::string (ZA0_ROM_DIR) + "/" + kFirmwareRev19.lowFile).good();
}

TEST_CASE ("Rev 19 firmware loads, verifies and has a far-jump reset vector", "[rom][needs-rom]")
{
    if (! romsAvailable())
        SKIP ("ROM files not present");

    std::string error;
    auto fw = FirmwareImage::load (ZA0_ROM_DIR, kFirmwareRev19, error);
    REQUIRE (fw.isValid());
    CHECK (error.empty());

    // JMP FAR E000:0000
    CHECK (fw.readPhysical (0xFFFF0) == 0xEA);
    CHECK (fw.readPhysical (0xFFFF1) == 0x00);
    CHECK (fw.readPhysical (0xFFFF2) == 0x00);
    CHECK (fw.readPhysical (0xFFFF3) == 0x00);
    CHECK (fw.readPhysical (0xFFFF4) == 0xE0);
}

TEST_CASE ("Branding patch removes the third-party name from the banner", "[rom][needs-rom]")
{
    if (! romsAvailable())
        SKIP ("ROM files not present");

    std::string error;
    auto fw = FirmwareImage::load (ZA0_ROM_DIR, kFirmwareRev19, error);
    REQUIRE (fw.isValid());

    const auto sizeBefore = fw.bytes().size();
    CHECK (fw.applyBranding() == 1);
    CHECK (fw.bytes().size() == sizeBefore);

    const char* banner = "      Music Workstation  ZA0";
    const auto& b = fw.bytes();
    CHECK (std::search (b.begin(), b.end(), banner, banner + std::strlen (banner)) != b.end());
}
