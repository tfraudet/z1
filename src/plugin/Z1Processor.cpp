// SPDX-License-Identifier: MIT
#include "plugin/Z1Processor.h"

#include "machine/FactoryReset.h"
#include "plugin/Z1Editor.h"

namespace {
constexpr double kMinSwitchHoldSeconds = 0.06;   // the firmware scans the switch matrix every ~37 ms
}

Z1Processor::Z1Processor()
    : AudioProcessor (BusesProperties().withOutput ("Output", juce::AudioChannelSet::stereo(), true))
{
    // ROM folder, by priority: Z1_ROM_DIR, the folder chosen with SYSTEM (machine-wide
    // preference, not saved in projects), then the default support folder.
    defaultRomDirectory().createDirectory();
    if (auto env = juce::SystemStats::getEnvironmentVariable ("Z1_ROM_DIR", {}); env.isNotEmpty())
        romDirectory_ = juce::File (env);
    else if (auto chosen = juce::File (preferences()->getValue ("romDirectory")); chosen.isDirectory())
        romDirectory_ = chosen;
    else
        romDirectory_ = defaultRomDirectory();

    addParameter (masterVolume_ = new juce::AudioParameterFloat (juce::ParameterID { "master", 1 }, "Master Volume",
                                                                  juce::NormalisableRange<float> (0.0f, 1.0f), 0.8f));
    midiOutMessage_.reserve (4096);
    loadRoms();
}

Z1Processor::~Z1Processor()
{
    pool_.removeAllJobs (true, 10000);
    if (hasCard()) ejectCard();
}

juce::File Z1Processor::supportDirectory()
{
   #if JUCE_MAC
    return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory).getChildFile ("Application Support/Zazart/Z1");
   #else
    return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory).getChildFile ("Zazart/Z1");
   #endif
}

juce::File Z1Processor::defaultRomDirectory()
{
    return supportDirectory().getChildFile ("roms");
}

std::unique_ptr<juce::PropertiesFile> Z1Processor::preferences()
{
    // Shared by every instance, plugin or standalone: Zazart/Z1/Preferences.settings.
    // Opened on demand (rarely used), so no object outlives the JUCE message thread.
    return std::make_unique<juce::PropertiesFile> (supportDirectory().getChildFile ("Preferences.settings"),
                                                   juce::PropertiesFile::Options());
}

void Z1Processor::setRomDirectory (const juce::File& dir)
{
    romDirectory_ = dir;
    // Remember the choice for every instance; choosing the default folder clears it.
    auto prefs = preferences();
    if (dir == defaultRomDirectory()) prefs->removeValue ("romDirectory");
    else prefs->setValue ("romDirectory", dir.getFullPathName());
    prefs->saveIfNeeded();
    loadRoms();
}

void Z1Processor::loadRoms()
{
    // The dumps may sit directly in the folder or in a "korgm1" subfolder (MAME layout).
    std::string error;
    auto fw = std::make_unique<z1::FirmwareImage> (
        z1::FirmwareImage::load (romDirectory_.getFullPathName().toStdString(), z1::kFirmwareRev19, error));
    if (const auto sub = romDirectory_.getChildFile ("korgm1"); ! fw->isValid() && sub.isDirectory())
    {
        std::string subError;
        auto alt = std::make_unique<z1::FirmwareImage> (
            z1::FirmwareImage::load (sub.getFullPathName().toStdString(), z1::kFirmwareRev19, subError));
        if (alt->isValid()) fw = std::move (alt);
    }

    // Keep the battery RAM when switching ROM folders.
    std::vector<std::uint8_t> ram;
    {
        const juce::SpinLock::ScopedLockType lock (machineLock_);
        if (machine_) ram = machine_->ram();
    }

    if (fw->isValid())
    {
        fw->applyBranding();
        romStatus_ = juce::String (z1::kFirmwareRev19.name) + " OK";
        const juce::SpinLock::ScopedLockType lock (machineLock_);
        machine_.reset();
        firmware_ = std::move (fw);
        createMachine (ram.empty() ? nullptr : &ram);
    }
    else
    {
        romStatus_ = juce::String (error) + " (" + romDirectory_.getFullPathName() + ")";
        const juce::SpinLock::ScopedLockType lock (machineLock_);
        machine_.reset();
        firmware_.reset();
    }
}

/// Must be called with machineLock_ held.
void Z1Processor::createMachine (const std::vector<std::uint8_t>* ram)
{
    machine_ = std::make_unique<z1::machine::M1Machine> (*firmware_);
    if (ram && ram->size() == machine_->ram().size())
    {
        machine_->ram() = *ram;
        machine_->reset();
    }
    machine_->setMidiOut ([this] (std::uint8_t b) { midiOutByte (b); });
    pendingRelease_ = 0;
    lastLcdRevision_ = ~0u;
}

void Z1Processor::prepareToPlay (double sampleRate, int)
{
    sampleRate_ = sampleRate > 0 ? sampleRate : 44100.0;
    clockRemainder_ = 0.0;
}

bool Z1Processor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    return layouts.getMainOutputChannelSet() == juce::AudioChannelSet::stereo();
}

// --- UI commands -----------------------------------------------------------------
void Z1Processor::push (const Command& c)
{
    const juce::SpinLock::ScopedLockType lock (pushLock_);
    const auto scope = fifo_.write (1);
    if (scope.blockSize1 > 0) commands_[size_t (scope.startIndex1)] = c;
}

void Z1Processor::applyCommands()
{
    auto& m = *machine_;
    const auto minHold = std::uint64_t (kMinSwitchHoldSeconds * z1::machine::M1Machine::kCpuClock);

    const auto scope = fifo_.read (fifo_.getNumReady());
    auto apply = [&] (const Command& c)
    {
        switch (c.type)
        {
            case Command::Switch:
                if (c.a < 0 || c.a >= 64) break;
                if (c.b) { m.setSwitch (c.a, true); switchDownAt_[size_t (c.a)] = m.clock(); pendingRelease_ &= ~(1ull << c.a); }
                else pendingRelease_ |= 1ull << c.a;
                break;
            case Command::Key:
                if (c.b > 0) m.keyboard().keyDown (c.a, c.b); else m.keyboard().keyUp (c.a);
                break;
            case Command::Damper: m.setDamper (c.b != 0); break;
            case Command::Adc:    m.setAdc (c.a, std::uint8_t (c.b)); break;
        }
    };
    for (int i = 0; i < scope.blockSize1; ++i) apply (commands_[size_t (scope.startIndex1 + i)]);
    for (int i = 0; i < scope.blockSize2; ++i) apply (commands_[size_t (scope.startIndex2 + i)]);

    // Releases are delayed so that short mouse clicks are still seen by the firmware.
    for (int code = 0; pendingRelease_ && code < 64; ++code)
        if ((pendingRelease_ >> code) & 1)
            if (m.clock() - switchDownAt_[size_t (code)] >= minHold)
            {
                m.setSwitch (code, false);
                pendingRelease_ &= ~(1ull << code);
            }
}

// --- display snapshot -----------------------------------------------------------
void Z1Processor::publishDisplay()
{
    const auto& lcd = machine_->lcd();
    if (lcd.revision() == lastLcdRevision_ && machine_->leds() == lastLeds_) return;
    lastLcdRevision_ = lcd.revision();
    lastLeds_ = machine_->leds();

    const int next = 1 - displayIndex_.load (std::memory_order_relaxed);
    auto& d = display_[size_t (next)];
    for (int r = 0; r < 2; ++r)
        for (int c = 0; c < 40; ++c)
            d.chars[size_t (r * 40 + c)] = lcd.charAt (r, c);
    d.cgram = lcd.cgram();
    d.leds = machine_->leds();
    d.displayOn = lcd.displayOn();
    d.cursorOn = lcd.cursorOn();
    d.blinkOn = lcd.blinkOn();
    int row = -1, column = -1;
    if (! lcd.cursorPosition (row, column)) row = column = -1;
    d.cursorRow = std::int8_t (row);
    d.cursorColumn = std::int8_t (column);
    displayIndex_.store (next, std::memory_order_release);
    displaySequence_.fetch_add (1, std::memory_order_release);
}

bool Z1Processor::readDisplay (Z1DisplayState& out, std::uint32_t& sequence) const
{
    const auto seq = displaySequence_.load (std::memory_order_acquire);
    if (seq == sequence) return false;
    out = display_[size_t (displayIndex_.load (std::memory_order_acquire))];
    // The audio thread may have published twice while we were copying: retry on the next tick.
    if (displaySequence_.load (std::memory_order_acquire) - seq > 1) return false;
    sequence = seq;
    return true;
}

// --- MIDI OUT -----------------------------------------------------------------------
void Z1Processor::midiOutByte (std::uint8_t b)
{
    if (! midiOutTarget_ || b == 0xFE) return;     // active sensing is not forwarded

    if (b >= 0xF8) { midiOutTarget_->addEvent (juce::MidiMessage (b), midiOutSample_); return; }
    if (b == 0xF0) { midiOutMessage_.assign (1, b); midiOutExpected_ = -1; return; }
    if (midiOutExpected_ < 0)
    {
        midiOutMessage_.push_back (b);
        if (b == 0xF7)
        {
            midiOutTarget_->addEvent (midiOutMessage_.data(), int (midiOutMessage_.size()), midiOutSample_);
            midiOutMessage_.clear();
            midiOutExpected_ = 0;
        }
        return;
    }
    if (b & 0x80)
    {
        midiOutRunning_ = b;
        midiOutMessage_.assign (1, b);
        const auto hi = b & 0xF0;
        midiOutExpected_ = (hi == 0xC0 || hi == 0xD0) ? 1 : (b >= 0xF0 ? 0 : 2);
    }
    else
    {
        if (midiOutMessage_.empty() && midiOutRunning_) midiOutMessage_.assign (1, midiOutRunning_);
        midiOutMessage_.push_back (b);
    }
    if (! midiOutMessage_.empty() && int (midiOutMessage_.size()) == midiOutExpected_ + 1)
    {
        midiOutTarget_->addEvent (midiOutMessage_.data(), int (midiOutMessage_.size()), midiOutSample_);
        midiOutMessage_.clear();
    }
}

// --- audio ------------------------------------------------------------------------------
void Z1Processor::runMachine (double samples)
{
    const double clocks = samples * z1::machine::M1Machine::kCpuClock / sampleRate_ + clockRemainder_;
    auto whole = std::int64_t (clocks);
    clockRemainder_ = clocks - double (whole);
    while (whole > 0) whole -= machine_->run (whole);
}

void Z1Processor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    juce::ScopedNoDenormals noDenormals;
    buffer.clear();

    const juce::SpinLock::ScopedTryLockType lock (machineLock_);
    if (! lock.isLocked() || ! machine_)
    {
        midi.clear();
        return;
    }

    juce::MidiBuffer out;
    midiOutTarget_ = &out;
    applyCommands();

    // MIDI IN goes through the V50 serial unit, interleaved at its sample position.
    int done = 0;
    for (const auto meta : midi)
    {
        const int pos = juce::jlimit (0, buffer.getNumSamples(), meta.samplePosition);
        midiOutSample_ = done;
        runMachine (pos - done);
        done = pos;
        const auto* data = meta.data;
        for (int i = 0; i < meta.numBytes; ++i) machine_->midiIn (data[i]);
    }
    midiOutSample_ = done;
    runMachine (buffer.getNumSamples() - done);

    midiOutTarget_ = nullptr;
    midi.swapWith (out);
    publishDisplay();

    // The sound chips are not emulated yet (phases 5/6): the output stays silent.
    // MASTER VOLUME is an analog control after the DAC: a smoothed gain with a cubic taper.
    const float v = masterVolume_->get();
    const float gain = v * v * v;
    buffer.applyGainRamp (0, buffer.getNumSamples(), lastGain_, gain);
    lastGain_ = gain;
}

juce::AudioProcessorEditor* Z1Processor::createEditor()
{
    return new Z1Editor (*this);
}

// --- card slot ---------------------------------------------------------------------------
bool Z1Processor::insertCard (const juce::File& file, juce::String& error)
{
    std::vector<std::uint8_t> image (z1::machine::M1Machine::kCardSize, 0xFF);
    if (file.existsAsFile())
    {
        juce::MemoryBlock data;
        if (! file.loadFileAsData (data) || data.getSize() > image.size())
        {
            error = "Not a 32 KB card image: " + file.getFileName();
            return false;
        }
        std::memcpy (image.data(), data.getData(), data.getSize());
    }
    if (cardFile_ != juce::File()) ejectCard();

    const juce::SpinLock::ScopedLockType lock (machineLock_);
    if (! machine_) { error = "No firmware loaded"; return false; }
    machine_->insertCard (std::move (image), true);
    cardFile_ = file;
    return true;
}

void Z1Processor::ejectCard()
{
    std::vector<std::uint8_t> image;
    {
        const juce::SpinLock::ScopedLockType lock (machineLock_);
        if (machine_ && machine_->cardInserted())
        {
            image = machine_->card();
            machine_->removeCard();
        }
    }
    if (! image.empty() && cardFile_ != juce::File())
        cardFile_.replaceWithData (image.data(), image.size());
    cardFile_ = juce::File();
}

// --- factory reset ------------------------------------------------------------------------
void Z1Processor::factoryReset (const juce::File& syx, std::function<void (juce::String)> onDone)
{
    if (! firmware_) { onDone ("No firmware loaded"); return; }

    juce::MemoryBlock data;
    if (! syx.loadFileAsData (data)) { onDone ("Cannot read " + syx.getFullPathName()); return; }

    std::vector<std::uint8_t> bytes (static_cast<const std::uint8_t*> (data.getData()),
                                     static_cast<const std::uint8_t*> (data.getData()) + data.getSize());
    pool_.addJob ([this, sysex = std::move (bytes), callback = std::move (onDone)]
    {
        // A private machine runs the whole procedure (~30 s of emulated time) off the audio thread.
        z1::machine::M1Machine scratch (*firmware_);
        std::string error;
        const bool ok = z1::machine::factoryReset (scratch, sysex, error);
        if (ok)
        {
            const juce::SpinLock::ScopedLockType lock (machineLock_);
            if (machine_)
            {
                machine_->ram() = scratch.ram();
                machine_->reset();
                lastLcdRevision_ = ~0u;
            }
        }
        juce::MessageManager::callAsync ([callback, msg = juce::String (error)] { callback (msg); });
    });
}

// --- state ---------------------------------------------------------------------------------
void Z1Processor::getStateInformation (juce::MemoryBlock& destData)
{
    juce::ValueTree state ("Z1State");
    state.setProperty ("version", 2, nullptr);
    state.setProperty ("master", masterVolume_->get(), nullptr);
    state.setProperty ("windowScale", editorScale, nullptr);
    if (cardFile_ != juce::File()) state.setProperty ("card", cardFile_.getFullPathName(), nullptr);
    {
        const juce::SpinLock::ScopedLockType lock (machineLock_);
        if (machine_)
        {
            juce::MemoryBlock ram (machine_->ram().data(), machine_->ram().size());
            state.setProperty ("ram", ram.toBase64Encoding(), nullptr);
        }
    }
    juce::MemoryOutputStream out (destData, false);
    state.writeToStream (out);
}

void Z1Processor::setStateInformation (const void* data, int sizeInBytes)
{
    auto state = juce::ValueTree::readFromData (data, static_cast<size_t> (sizeInBytes));
    if (! state.isValid() || ! state.hasType ("Z1State"))
        return;

    if (state.hasProperty ("master")) *masterVolume_ = float (state.getProperty ("master"));
    if (state.hasProperty ("windowScale")) editorScale = juce::jlimit (0.5f, 2.0f, float (state.getProperty ("windowScale")));

    juce::MemoryBlock ram;
    if (ram.fromBase64Encoding (state.getProperty ("ram").toString())
        && ram.getSize() == z1::machine::M1Machine::kRamSize)
    {
        const juce::SpinLock::ScopedLockType lock (machineLock_);
        if (machine_)
        {
            std::memcpy (machine_->ram().data(), ram.getData(), ram.getSize());
            machine_->reset();     // power cycle with the restored battery RAM
            lastLcdRevision_ = ~0u;
        }
    }

    if (const juce::String card = state.getProperty ("card").toString(); card.isNotEmpty())
    {
        juce::String error;
        insertCard (juce::File (card), error);
    }
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new Z1Processor();
}
