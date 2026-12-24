// SPDX-License-Identifier: MIT
#pragma once

#include <juce_data_structures/juce_data_structures.h>

namespace za0::support {

/// ~/Library/Application Support/Zazart/ZA0 on macOS, %APPDATA%\Zazart\ZA0 on Windows.
juce::File directory();

/// ZA0 was called Z1 up to version 1.0.1: on first launch, copies the Zazart/Z1 folder (ROMs,
/// factory data, settings) to Zazart/ZA0. The old folder is left as it is, Z1 may still use it.
/// To be called before anything reads or creates the support folder.
void migrateLegacyFolder();

/// Same, between two given folders. Does nothing if `target` exists or `legacy` does not.
/// Returns true if the data was copied.
bool migrateLegacyFolder (const juce::File& legacy, const juce::File& target);

} // namespace za0::support
