// SPDX-License-Identifier: MIT
#include "SupportFolder.h"

namespace za0::support {

juce::File directory()
{
    const auto appData = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory);
   #if JUCE_MAC
    return appData.getChildFile ("Application Support/Zazart/ZA0");
   #else
    return appData.getChildFile ("Zazart/ZA0");
   #endif
}

void migrateLegacyFolder()
{
    const auto target = directory();
    migrateLegacyFolder (target.getSiblingFile ("Z1"), target);
}

bool migrateLegacyFolder (const juce::File& legacy, const juce::File& target)
{
    if (target.exists() || ! legacy.isDirectory()) return false;

    // Copied under a temporary name, then renamed: an interrupted copy or two instances
    // starting together never leave a partial support folder.
    const auto temp = target.getSiblingFile (target.getFileName() + ".migrating-" + juce::Uuid().toString());
    bool ok = legacy.copyDirectoryTo (temp);

    if (const auto settings = temp.getChildFile ("Z1.settings"); ok && settings.existsAsFile())
        ok = settings.moveFileTo (temp.getChildFile ("ZA0.settings"));

    if (const auto file = temp.getChildFile ("Preferences.settings"); ok && file.existsAsFile())
    {
        // A ROM folder chosen inside the old folder now points to its copy.
        juce::PropertiesFile prefs (file, juce::PropertiesFile::Options());
        const auto path = prefs.getValue ("romDirectory");
        if (juce::File::isAbsolutePath (path) && juce::File (path).isAChildOf (legacy))
        {
            prefs.setValue ("romDirectory", target.getChildFile (juce::File (path).getRelativePathFrom (legacy)).getFullPathName());
            ok = prefs.save();
        }
    }

    ok = ok && ! target.exists() && temp.moveFileTo (target);
    if (! ok) temp.deleteRecursively();
    return ok;
}

} // namespace za0::support
