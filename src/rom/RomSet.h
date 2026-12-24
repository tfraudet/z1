// SPDX-License-Identifier: MIT
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace za0 {

/// Known firmware dump. ROMs are never embedded: the user supplies them at runtime.
struct FirmwareInfo
{
    const char* name;
    const char* highFile;  ///< odd bytes  (D8-D15), IC23
    const char* lowFile;   ///< even bytes (D0-D7),  IC32
    const char* highSha1;
    const char* lowSha1;
};

/// Firmware rev 19 (IC23 880219 / IC32 880319).
extern const FirmwareInfo kFirmwareRev19;

/// The 128 KiB program ROM, interleaved and ready to be mapped at E0000-FFFFF.
class FirmwareImage
{
public:
    static constexpr std::uint32_t kSize = 0x20000;
    static constexpr std::uint32_t kBase = 0xE0000;

    /// Builds the image from the two 64 KiB EPROM dumps (low = even bytes, high = odd bytes).
    static FirmwareImage fromHalves (const std::vector<std::uint8_t>& low,
                                     const std::vector<std::uint8_t>& high);

    /// Loads and verifies `info` from `directory`. On failure returns an empty image and fills `error`.
    static FirmwareImage load (const std::string& directory, const FirmwareInfo& info, std::string& error);

    bool isValid() const noexcept { return data_.size() == kSize; }
    const std::vector<std::uint8_t>& bytes() const noexcept { return data_; }

    std::uint8_t readPhysical (std::uint32_t address) const noexcept
    {
        return data_[(address - kBase) & (kSize - 1)];
    }

    /// Replaces the boot banner so that no third-party brand is shown on the LCD.
    /// Only patches the in-memory copy; returns the number of strings replaced.
    int applyBranding();

private:
    std::vector<std::uint8_t> data_;
};

/// Reads a whole file. Returns false if it cannot be read.
bool readFile (const std::string& path, std::vector<std::uint8_t>& out);

} // namespace za0
