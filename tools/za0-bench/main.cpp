// SPDX-License-Identifier: MIT
//
// za0-bench: runs the plugin processor without a host, with the ROMs and factory data of
// the user's support folder (Application Support/Zazart/ZA0).
//   1. CPU cost of processBlock at 44.1 kHz, 512-sample blocks, stereo then 4 outputs,
//      with 8-note chords and program changes;
//   2. state round trip: the memory and the selected program or combination survive
//      save + restore (a new instance, as when a DAW project is reopened).
#include "plugin/SupportFolder.h"
#include "plugin/Za0Processor.h"
#include "machine/Panel.h"

#include <chrono>
#include <cstdio>

namespace {

constexpr double kRate = 44100.0;
constexpr int kBlock = 512;

void waitIdle (Za0Processor& p)
{
    while (p.isLoadingFactoryData()) juce::Thread::sleep (50);
}

/// Runs `seconds` of audio; `events` adds MIDI to the block starting at `sample`.
/// Returns the CPU time spent in processBlock.
double run (Za0Processor& p, double seconds, int channels, const std::function<void (juce::int64, juce::MidiBuffer&)>& events = {})
{
    juce::AudioBuffer<float> buffer (channels, kBlock);
    juce::MidiBuffer midi;
    double cpu = 0;
    const auto blocks = juce::int64 (seconds * kRate / kBlock);
    for (juce::int64 b = 0; b < blocks; ++b)
    {
        midi.clear();
        if (events) events (b * kBlock, midi);
        const auto t0 = std::chrono::steady_clock::now();
        p.processBlock (buffer, midi);
        cpu += std::chrono::duration<double> (std::chrono::steady_clock::now() - t0).count();
    }
    return cpu;
}

void prepare (Za0Processor& p, bool fourOutputs)
{
    p.releaseResources();
    auto layout = p.getBusesLayout();
    if (layout.outputBuses.size() > 1)
        layout.outputBuses.getReference (1) = fourOutputs ? juce::AudioChannelSet::stereo() : juce::AudioChannelSet::disabled();
    if (! p.setBusesLayout (layout)) std::printf ("layout refused\n");
    p.setRateAndBufferSizeDetails (kRate, kBlock);
    p.prepareToPlay (kRate, kBlock);
}

juce::String lcdLine (Za0Processor& p, int row)
{
    Za0DisplayState s;
    std::uint32_t seq = 0;
    if (! p.readDisplay (s, seq)) return {};
    juce::String line;
    for (int c = 0; c < 40; ++c)
    {
        const auto ch = s.chars[size_t (row * 40 + c)];
        line += (ch >= 32 && ch < 127) ? juce::String::charToString (juce::juce_wchar (ch)) : juce::String ("?");
    }
    return line.trimEnd();
}

juce::MemoryBlock ramOf (Za0Processor& p)
{
    juce::MemoryBlock state, ram;
    p.getStateInformation (state);
    const auto tree = juce::ValueTree::readFromData (state.getData(), state.getSize());
    ram.fromBase64Encoding (tree.getProperty ("ram").toString());
    return ram;
}

/// The chord pattern: 8 notes for 1.5 s every 2 s, a program change every 4 s.
void chords (juce::int64 sample, juce::MidiBuffer& midi)
{
    const auto period = juce::int64 (2.0 * kRate);
    const auto pos = sample % period, cycle = sample / period;
    const int root = 36 + int (cycle % 5) * 3;
    const int notes[8] { 0, 7, 12, 16, 19, 24, 28, 31 };
    if (pos < kBlock)
    {
        if (cycle % 2 == 0) midi.addEvent (juce::MidiMessage::programChange (1, int (cycle / 2) % 100), 0);
        for (int n : notes) midi.addEvent (juce::MidiMessage::noteOn (1, root + n, std::uint8_t (110)), 1);
    }
    const auto off = juce::int64 (1.5 * kRate);
    if (pos <= off && pos + kBlock > off)
        for (int n : notes) midi.addEvent (juce::MidiMessage::noteOff (1, root + n), int (off - pos));
}

/// Copy of the support folder of Z1, the former name (in a temporary folder).
bool checkMigration()
{
    const auto root = juce::File::createTempFile ("za0-migration");
    const auto legacy = root.getChildFile ("Z1"), target = root.getChildFile ("ZA0");
    legacy.getChildFile ("roms/sub").createDirectory();
    legacy.getChildFile ("roms/sub/a.bin").replaceWithText ("rom");
    legacy.getChildFile ("Z1.settings").replaceWithText ("settings");
    {
        juce::PropertiesFile prefs (legacy.getChildFile ("Preferences.settings"), juce::PropertiesFile::Options());
        prefs.setValue ("romDirectory", legacy.getChildFile ("roms/sub").getFullPathName());
        prefs.setValue ("windowScale", 1.25);
        prefs.save();
    }
    bool ok = za0::support::migrateLegacyFolder (legacy, target);
    ok = ok && target.getChildFile ("roms/sub/a.bin").loadFileAsString() == "rom"
            && target.getChildFile ("ZA0.settings").loadFileAsString() == "settings"
            && ! target.getChildFile ("Z1.settings").exists()
            && legacy.getChildFile ("Z1.settings").loadFileAsString() == "settings"
            && root.getNumberOfChildFiles (juce::File::findFilesAndDirectories) == 2;
    juce::PropertiesFile prefs (target.getChildFile ("Preferences.settings"), juce::PropertiesFile::Options());
    ok = ok && juce::File (prefs.getValue ("romDirectory")) == target.getChildFile ("roms/sub")
            && juce::exactlyEqual (prefs.getDoubleValue ("windowScale"), 1.25);
    ok = ok && ! za0::support::migrateLegacyFolder (legacy, target);      // only once
    root.deleteRecursively();
    return ok;
}

/// The same state under the type name written by Z1.
juce::MemoryBlock asLegacyState (const juce::MemoryBlock& state)
{
    juce::ValueTree legacy ("Z1State");
    legacy.copyPropertiesFrom (juce::ValueTree::readFromData (state.getData(), state.getSize()), nullptr);
    juce::MemoryBlock out;
    juce::MemoryOutputStream stream (out, false);
    legacy.writeToStream (stream);
    stream.flush();
    return out;
}

} // namespace

int main()
{
    juce::ScopedJuceInitialiser_GUI juce;
    int failures = 0;

    const bool migrated = checkMigration();
    std::printf ("migration of the Z1 folder: %s\n", migrated ? "ok" : "FAILED");
    if (! migrated) ++failures;

    auto a = std::make_unique<Za0Processor>();
    if (! a->isFirmwareLoaded() || ! a->isPcmLoaded())
    {
        std::printf ("ROMs not usable: %s\n", a->getRomStatus().toRawUTF8());
        return 2;
    }
    waitIdle (*a);

    // --- CPU ---
    for (const bool four : { false, true })
    {
        prepare (*a, four);
        run (*a, 3.0, four ? 4 : 2);                      // boot
        constexpr double seconds = 40.0;
        const double cpu = run (*a, seconds, four ? 4 : 2, chords);
        const double percent = 100.0 * cpu / seconds;
        std::printf ("CPU %s: %.1f %% of a core (%.2f s for %.0f s of audio)\n", four ? "4 outputs" : "stereo   ",
                     percent, cpu, seconds);
        if (percent >= 15.0) ++failures;
    }

    // --- state round trip, in PROG mode (program 07) then COMBI mode (combination 12) ---
    for (const bool combi : { false, true })
    {
        prepare (*a, false);
        if (combi)
        {
            a->panelSwitch (za0::machine::switchCode ("combi"), true);
            run (*a, 0.2, 2);
            a->panelSwitch (za0::machine::switchCode ("combi"), false);
            run (*a, 0.5, 2);
        }
        const int number = combi ? 12 : 7;
        run (*a, 1.0, 2, [number] (juce::int64 s, juce::MidiBuffer& m)
             { if (s == 0) m.addEvent (juce::MidiMessage::programChange (1, number), 0); });
        run (*a, 1.0, 2);
        const auto lineA = lcdLine (*a, 0);
        juce::MemoryBlock state;
        a->getStateInformation (state);
        if (combi) state = asLegacyState (state);         // also covers the states saved by Z1
        const auto ramA = ramOf (*a);

        auto b = std::make_unique<Za0Processor>();
        b->setStateInformation (state.getData(), int (state.getSize()));
        waitIdle (*b);
        prepare (*b, false);
        run (*b, 4.0, 2);
        const auto lineB = lcdLine (*b, 0);
        const auto ramB = ramOf (*b);

        // Program and combination banks and global data: C000-FFFF of the battery RAM.
        const bool same = ramA.getSize() == ramB.getSize() && ramA.getSize() > 0xC000
                          && std::memcmp (static_cast<const char*> (ramA.getData()) + 0xC000,
                                          static_cast<const char*> (ramB.getData()) + 0xC000, ramA.getSize() - 0xC000) == 0;
        std::printf ("state: saved \"%s\", restored \"%s\", memory C000-FFFF %s\n", lineA.toRawUTF8(), lineB.toRawUTF8(),
                     same ? "same" : "DIFFERENT");
        if (lineA != lineB || ! lineA.containsWholeWord (combi ? "I12" : "I07") || ! same) ++failures;
    }

    std::printf (failures == 0 ? "bench passed\n" : "bench FAILED\n");
    return failures == 0 ? 0 : 1;
}
