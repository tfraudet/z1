// SPDX-License-Identifier: MIT
#include "plugin/Za0Processor.h"

#include "machine/FactoryReset.h"
#include "machine/Panel.h"
#include "plugin/SupportFolder.h"
#include "plugin/Za0Editor.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>

namespace {
constexpr double kMinSwitchHoldSeconds = 0.06;   // the firmware scans the switch matrix every ~37 ms
}

Za0Processor::Za0Processor()
    : AudioProcessor (BusesProperties()
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Out 3/4", juce::AudioChannelSet::stereo(), false))
{
    // ROM folder, by priority: ZA0_ROM_DIR, the folder chosen with SYSTEM (machine-wide
    // preference, not saved in projects), then the default support folder.
    za0::support::migrateLegacyFolder();
    defaultRomDirectory().createDirectory();
    if (auto env = juce::SystemStats::getEnvironmentVariable ("ZA0_ROM_DIR", {}); env.isNotEmpty())
        romDirectory_ = juce::File (env);
    else if (auto chosen = juce::File (preferences()->getValue ("romDirectory")); chosen.isDirectory())
        romDirectory_ = chosen;
    else
        romDirectory_ = defaultRomDirectory();

    editorScale = juce::jlimit (kMinEditorScale, kMaxEditorScale,
                                float (preferences()->getDoubleValue ("windowScale", editorScale.load())));

    addParameter (masterVolume_ = new juce::AudioParameterFloat (juce::ParameterID { "master", 1 }, "Master Volume",
                                                                  juce::NormalisableRange<float> (0.0f, 1.0f), 1.0f));
    addParameter (joystickX_ = new juce::AudioParameterFloat (juce::ParameterID { "joystickX", 1 }, "Joystick X (Pitch)",
                                                               juce::NormalisableRange<float> (-1.0f, 1.0f), 0.0f));
    addParameter (joystickY_ = new juce::AudioParameterFloat (juce::ParameterID { "joystickY", 1 }, "Joystick Y (Mod)",
                                                               juce::NormalisableRange<float> (-1.0f, 1.0f), 0.0f));
    addParameter (value_ = new juce::AudioParameterFloat (juce::ParameterID { "value", 1 }, "Value Slider",
                                                           juce::NormalisableRange<float> (0.0f, 1.0f), 0.0f));
    midiOutMessage_.reserve (4096);
    loadRoms();
}

Za0Processor::~Za0Processor()
{
    pool_.removeAllJobs (true, 10000);
    if (hasCard()) ejectCard();
}

juce::File Za0Processor::supportDirectory()
{
    return za0::support::directory();
}

juce::File Za0Processor::defaultRomDirectory()
{
    return supportDirectory().getChildFile ("roms");
}

std::unique_ptr<juce::PropertiesFile> Za0Processor::preferences()
{
    // Shared by every instance, plugin or standalone: Zazart/ZA0/Preferences.settings.
    // Opened on demand (rarely used), so no object outlives the JUCE message thread.
    return std::make_unique<juce::PropertiesFile> (supportDirectory().getChildFile ("Preferences.settings"),
                                                   juce::PropertiesFile::Options());
}

void Za0Processor::saveDefaultEditorScale (float scale)
{
    auto prefs = preferences();
    prefs->setValue ("windowScale", double (scale));
    prefs->saveIfNeeded();
}

void Za0Processor::setRomDirectory (const juce::File& dir)
{
    romDirectory_ = dir;
    // Remember the choice for every instance; choosing the default folder clears it.
    auto prefs = preferences();
    if (dir == defaultRomDirectory()) prefs->removeValue ("romDirectory");
    else prefs->setValue ("romDirectory", dir.getFullPathName());
    prefs->saveIfNeeded();
    loadRoms();
}

void Za0Processor::loadRoms()
{
    // The dumps may sit directly in the folder or in a "korgm1" subfolder (MAME layout).
    std::string error;
    auto fw = std::make_unique<za0::FirmwareImage> (
        za0::FirmwareImage::load (romDirectory_.getFullPathName().toStdString(), za0::kFirmwareRev19, error));
    if (const auto sub = romDirectory_.getChildFile ("korgm1"); ! fw->isValid() && sub.isDirectory())
    {
        std::string subError;
        auto alt = std::make_unique<za0::FirmwareImage> (
            za0::FirmwareImage::load (sub.getFullPathName().toStdString(), za0::kFirmwareRev19, subError));
        if (alt->isValid()) fw = std::move (alt);
    }

    // Keep the battery RAM when switching ROM folders (or the one restored before any
    // firmware was found).
    std::vector<std::uint8_t> ram;
    {
        const juce::SpinLock::ScopedLockType lock (machineLock_);
        if (machine_) ram = machine_->ram();
        else ram = pendingRam_;
    }

    // PCM and DSP mask ROMs: optional, the instrument is silent without them.
    std::string pcmError;
    auto pcm = std::make_unique<za0::PcmRom> (za0::PcmRom::load (romDirectory_.getFullPathName().toStdString(), pcmError));
    if (const auto sub = romDirectory_.getChildFile ("korgm1"); ! pcm->isValid() && sub.isDirectory())
    {
        std::string subError;
        auto alt = std::make_unique<za0::PcmRom> (za0::PcmRom::load (sub.getFullPathName().toStdString(), subError));
        if (alt->isValid()) pcm = std::move (alt);
    }

    if (fw->isValid())
    {
        fw->applyBranding();
        romStatus_ = juce::String (za0::kFirmwareRev19.name) + " OK";
        romStatus_ += pcm->isValid() ? ", PCM OK" : ", no sound: " + juce::String (pcmError);
        const juce::SpinLock::ScopedLockType lock (machineLock_);
        machine_.reset();
        firmware_ = std::move (fw);
        pcm_ = pcm->isValid() ? std::move (pcm) : nullptr;
        createMachine (ram.empty() ? nullptr : &ram);
        pendingRam_.clear();
    }
    else
    {
        romStatus_ = juce::String (error) + " (" + romDirectory_.getFullPathName() + ")";
        const juce::SpinLock::ScopedLockType lock (machineLock_);
        if (! ram.empty()) pendingRam_ = ram;
        machine_.reset();
        firmware_.reset();
        pcm_.reset();
        return;
    }

    loadFactoryDataIfBlank();
}

bool Za0Processor::isBlankMemory (const std::vector<std::uint8_t>& ram)
{
    // Never initialised, or initialised by the firmware without any data loaded: the 100
    // programs and the 100 combinations all carry their default name.
    if (std::all_of (ram.begin(), ram.end(), [] (std::uint8_t b) { return b == 0; })) return true;
    const auto count = [&ram] (const char* name)
    {
        int n = 0;
        const auto len = std::strlen (name);
        for (auto it = std::search (ram.begin(), ram.end(), name, name + len); it != ram.end();
             it = std::search (it + 1, ram.end(), name, name + len))
            ++n;
        return n;
    };
    return count ("Init Prog") >= 100 && count ("Init Combi") >= 100;
}

void Za0Processor::loadFactoryDataIfBlank()
{
    // First launch: load the factory data found in the support folder, as if the user had chosen
    // SYSTEM > Factory reset. A memory with real data restored meanwhile by the host wins.
    if (! firmware_ || loadingFactoryData_.load()) return;
    {
        const juce::SpinLock::ScopedLockType lock (machineLock_);
        if (! machine_ || ! isBlankMemory (machine_->ram())) return;
    }
    const auto syx = findFactoryData();
    juce::MemoryBlock data;
    if (! syx.existsAsFile() || ! syx.loadFileAsData (data)) return;
    stateRestored_ = false;
    startFactoryReset ({ static_cast<const std::uint8_t*> (data.getData()),
                         static_cast<const std::uint8_t*> (data.getData()) + data.getSize() },
                       true, nullptr);
}

juce::File Za0Processor::findFactoryData()
{
    for (const auto& f : supportDirectory().findChildFiles (juce::File::findFiles, false, "*.syx"))
        if (f.getFileName().equalsIgnoreCase ("M1preld.syx"))
            return f;
    return {};
}

/// Must be called with machineLock_ held.
void Za0Processor::createMachine (const std::vector<std::uint8_t>* ram)
{
    machine_ = std::make_unique<za0::machine::M1Machine> (*firmware_);
    machine_->setSoundRoms (pcm_.get());
    scriptSize_ = scriptPos_ = 0;
    if (ram && ram->size() == machine_->ram().size())
    {
        machine_->ram() = *ram;
        machine_->reset();
        scheduleSelection (*ram);
    }
    machine_->setMidiOut ([this] (std::uint8_t b) { midiOutByte (b); });
    using M = za0::machine::M1Machine;
    lastAdc_ = { machine_->adc (M::AdcPitch), machine_->adc (M::AdcModulation), machine_->adc (M::AdcValue) };
    pendingRelease_ = 0;
    lastLcdRevision_ = ~0u;
}

void Za0Processor::prepareToPlay (double sampleRate, int)
{
    using za0::sound::SoundChips;
    sampleRate_ = sampleRate > 0 ? sampleRate : 44100.0;
    ratio_ = SoundChips::kSampleRate / sampleRate_;

    // Worst case per slice: kMaxSlice host samples, plus the resampler's look-ahead.
    const auto internal = size_t (std::ceil (kMaxSlice * ratio_)) + 64;
    for (auto& b : buses_) b.assign (internal, 0.0f);
    for (auto& f : fifo_) f.assign (2 * internal, 0.0f);
    fifoCount_ = 0;
    resampler_.prepare (ratio_, kMaxSlice);
    // The resampler delays the sound by 32 sound chip samples (1 ms) at 44.1 kHz and above.
    setLatencySamples (juce::roundToInt (resampler_.latency() / ratio_));
}

bool Za0Processor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    // Outputs 1/2 always; outputs 3/4 optional (they also reach 1/2 through the program's
    // output 3/4 pans).
    if (layouts.getMainOutputChannelSet() != juce::AudioChannelSet::stereo()) return false;
    if (layouts.outputBuses.size() > 1)
    {
        const auto aux = layouts.getChannelSet (false, 1);
        if (! aux.isDisabled() && aux != juce::AudioChannelSet::stereo()) return false;
    }
    return layouts.inputBuses.isEmpty();
}

// --- UI commands -----------------------------------------------------------------
void Za0Processor::push (const Command& c)
{
    const juce::SpinLock::ScopedLockType lock (pushLock_);
    const auto scope = commandFifo_.write (1);
    if (scope.blockSize1 > 0) commands_[size_t (scope.startIndex1)] = c;
}

void Za0Processor::applyCommands()
{
    auto& m = *machine_;
    const auto minHold = std::uint64_t (kMinSwitchHoldSeconds * za0::machine::M1Machine::kCpuClock);

    const auto scope = commandFifo_.read (commandFifo_.getNumReady());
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

void Za0Processor::scheduleSelection (const std::vector<std::uint8_t>& ram)
{
    using M = za0::machine::M1Machine;
    using za0::machine::switchCode;
    scriptSize_ = scriptPos_ = 0;
    scriptStart_ = machine_->clock();
    if (ram.size() <= M::kRamCombi) return;
    const int mode = ram[M::kRamMode];
    if (mode != M::ModeProg && mode != M::ModeCombi) return;
    const int number = ram[mode == M::ModeProg ? M::kRamProgram : M::kRamCombi];
    if (number <= 0 || number > 99) return;

    // The firmware accepts keys ~2 s after the power cycle: mode key, then two digits.
    const char* digits[] { "0", "1", "2", "3", "4", "5", "6", "7", "8", "9" };
    const int keys[3] { switchCode (mode == M::ModeProg ? "prog" : "combi"), switchCode (digits[number / 10]),
                        switchCode (digits[number % 10]) };
    for (int k = 0; k < 3; ++k)
    {
        const double at = 2.2 + 0.25 * k;
        script_[size_t (scriptSize_++)] = { at, keys[k], true };
        script_[size_t (scriptSize_++)] = { at + 0.1, keys[k], false };
    }
}

void Za0Processor::runSelectionScript()
{
    auto& m = *machine_;
    while (scriptPos_ < scriptSize_)
    {
        const auto& s = script_[size_t (scriptPos_)];
        if (double (m.clock() - scriptStart_) < s.at * za0::machine::M1Machine::kCpuClock) break;
        m.setSwitch (s.code, s.down);
        ++scriptPos_;
    }
}

void Za0Processor::applyControlParameters()
{
    using M = za0::machine::M1Machine;
    const auto code = [] (float v) { return juce::jlimit (0, 255, juce::roundToInt (v * 255.0f)); };
    const std::array<int, 3> now { code ((joystickX_->get() + 1.0f) * 0.5f), code ((joystickY_->get() + 1.0f) * 0.5f),
                                   code (value_->get()) };
    const int channels[3] { M::AdcPitch, M::AdcModulation, M::AdcValue };
    for (size_t i = 0; i < 3; ++i)
        if (now[i] != lastAdc_[i])
        {
            machine_->setAdc (channels[i], std::uint8_t (now[i]));
            lastAdc_[i] = now[i];
        }
}

// --- display snapshot -----------------------------------------------------------
void Za0Processor::publishDisplay()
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

bool Za0Processor::readDisplay (Za0DisplayState& out, std::uint32_t& sequence) const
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
void Za0Processor::midiOutByte (std::uint8_t b)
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
void Za0Processor::renderInternal (int n)
{
    using za0::sound::SoundChips;
    while (n > 0)
    {
        const int k = std::min (n, int (buses_[0].size()));
        float* out[za0::sound::Mde::kOutputs] { buses_[0].data(), buses_[1].data(), buses_[2].data(), buses_[3].data() };
        machine_->render (k, out);

        const int room = std::min (k, int (fifo_[0].size()) - fifoCount_);
        for (size_t o = 0; o < fifo_.size(); ++o)
            for (int i = 0; i < room; ++i)
                fifo_[o][size_t (fifoCount_ + i)] = out[o][i] * kOutputGain;
        fifoCount_ += room;
        n -= k;
    }
}

void Za0Processor::renderHost (float* const* outs, int n, int hostOffset, int hostEnd, const juce::MidiBuffer& midi)
{
    // Sound chip samples needed by the resampler for `n` output samples (with margin).
    const int needed = int (std::ceil (n * ratio_)) + 4;
    const int toRender = std::max (0, needed - fifoCount_);

    // MIDI IN goes through the V50 serial unit, at its position within the slice.
    int done = 0;
    for (auto it = midi.findNextSamplePosition (hostOffset); it != midi.cend(); ++it)
    {
        const auto meta = *it;
        if (meta.samplePosition >= hostEnd) break;
        const int at = juce::jlimit (0, toRender, int ((meta.samplePosition - hostOffset) * ratio_));
        midiOutSample_ = juce::jlimit (hostOffset, hostOffset + n - 1, meta.samplePosition);
        renderInternal (at - done);
        done = std::max (done, at);
        for (int i = 0; i < meta.numBytes; ++i) machine_->midiIn (meta.data[i]);
    }
    midiOutSample_ = hostOffset;
    renderInternal (toRender - done);

    // Outputs 1-4 in lockstep; a disabled bus (null output) is kept in step but not computed.
    const float* in[4] = { fifo_[0].data(), fifo_[1].data(), fifo_[2].data(), fifo_[3].data() };
    const int used = resampler_.process (in, outs, n);
    const int keep = std::max (0, fifoCount_ - used);
    for (auto& f : fifo_) std::memmove (f.data(), f.data() + used, size_t (keep) * sizeof (float));
    fifoCount_ = keep;
}

void Za0Processor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    juce::ScopedNoDenormals noDenormals;
    buffer.clear();

    const juce::SpinLock::ScopedTryLockType lock (machineLock_);
    if (! lock.isLocked() || ! machine_ || buses_[0].empty())
    {
        midi.clear();
        return;
    }

    juce::MidiBuffer out;
    midiOutTarget_ = &out;
    applyCommands();
    applyControlParameters();
    runSelectionScript();

    // Outputs 1/2 on the main bus, 3/4 on the auxiliary bus when the host enabled it.
    const int total = buffer.getNumSamples();
    auto main = getBusBuffer (buffer, false, 0);
    float* channels[4] { main.getWritePointer (0), main.getNumChannels() > 1 ? main.getWritePointer (1) : nullptr,
                         nullptr, nullptr };
    if (getBusCount (false) > 1 && getBus (false, 1)->isEnabled())
    {
        auto aux = getBusBuffer (buffer, false, 1);
        for (int c = 0; c < std::min (2, aux.getNumChannels()); ++c) channels[2 + c] = aux.getWritePointer (c);
    }
    for (int pos = 0; pos < total; pos += kMaxSlice)
    {
        const int n = std::min (kMaxSlice, total - pos);
        const int end = pos + n >= total ? std::numeric_limits<int>::max() : pos + n;   // late events go in the last slice
        float* outs[4];
        for (int c = 0; c < 4; ++c) outs[c] = channels[c] != nullptr ? channels[c] + pos : nullptr;
        renderHost (outs, n, pos, end, midi);
    }

    midiOutTarget_ = nullptr;
    midi.swapWith (out);
    publishDisplay();

    // MASTER VOLUME is an analog control after the DAC: a smoothed gain with a cubic taper.
    const float v = masterVolume_->get();
    const float gain = v * v * v;
    buffer.applyGainRamp (0, total, lastGain_, gain);
    lastGain_ = gain;
}

juce::AudioProcessorEditor* Za0Processor::createEditor()
{
    return new Za0Editor (*this);
}

// --- card slot ---------------------------------------------------------------------------
bool Za0Processor::insertCard (const juce::File& file, bool readOnly, juce::String& error)
{
    std::vector<std::uint8_t> image (za0::machine::M1Machine::kCardSize, 0xFF);
    if (file.existsAsFile())
    {
        juce::MemoryBlock data;
        if (! file.loadFileAsData (data) || data.getSize() == 0 || data.getSize() > image.size())
        {
            error = "Not a 32 KB card image: " + file.getFileName();
            return false;
        }
        std::memcpy (image.data(), data.getData(), data.getSize());
        readOnly = readOnly || ! file.hasWriteAccess();
    }
    else if (readOnly)
    {
        error = "ROM card image not found: " + file.getFullPathName();
        return false;
    }
    if (cardFile_ != juce::File()) ejectCard();

    const juce::SpinLock::ScopedLockType lock (machineLock_);
    if (! machine_) { error = "No firmware loaded"; return false; }
    machine_->insertCard (std::move (image), ! readOnly);
    cardFile_ = file;
    cardReadOnly_ = readOnly;
    return true;
}

void Za0Processor::flushCard()
{
    if (cardFile_ == juce::File() || cardReadOnly_) return;
    std::vector<std::uint8_t> image;
    {
        const juce::SpinLock::ScopedLockType lock (machineLock_);
        if (! machine_ || ! machine_->cardInserted()) return;
        // A new card is written once even if untouched, so that the file exists.
        if (! machine_->cardModified() && cardFile_.existsAsFile()) return;
        image = machine_->card();
        machine_->clearCardModified();
    }
    cardFile_.replaceWithData (image.data(), image.size());
}

void Za0Processor::ejectCard()
{
    flushCard();
    {
        const juce::SpinLock::ScopedLockType lock (machineLock_);
        if (machine_) machine_->removeCard();
    }
    cardFile_ = juce::File();
    cardReadOnly_ = false;
}

// --- factory reset ------------------------------------------------------------------------
void Za0Processor::factoryReset (const juce::File& syx, std::function<void (juce::String)> onDone)
{
    if (! firmware_) { onDone ("No firmware loaded"); return; }

    juce::MemoryBlock data;
    if (! syx.loadFileAsData (data)) { onDone ("Cannot read " + syx.getFullPathName()); return; }

    startFactoryReset ({ static_cast<const std::uint8_t*> (data.getData()),
                         static_cast<const std::uint8_t*> (data.getData()) + data.getSize() },
                       false, std::move (onDone));
}

void Za0Processor::startFactoryReset (std::vector<std::uint8_t> data, bool automatic, std::function<void (juce::String)> onDone)
{
    if (! firmware_) return;
    loadingFactoryData_ = true;
    pool_.addJob ([this, fw = *firmware_, sysex = std::move (data), automatic, callback = std::move (onDone)]
    {
        // A private machine runs the whole procedure (~30 s of emulated time) off the audio thread.
        za0::machine::M1Machine scratch (fw);
        std::string error;
        const bool ok = za0::machine::factoryReset (scratch, sysex, error);
        if (ok && ! (automatic && stateRestored_.load()))
        {
            const juce::SpinLock::ScopedLockType lock (machineLock_);
            if (machine_)
            {
                machine_->ram() = scratch.ram();
                machine_->reset();
                scriptSize_ = scriptPos_ = 0;
                lastLcdRevision_ = ~0u;
            }
        }
        loadingFactoryData_ = false;
        if (callback)
            juce::MessageManager::callAsync ([callback, msg = juce::String (error)] { callback (msg); });
    });
}

// --- state ---------------------------------------------------------------------------------
void Za0Processor::getStateInformation (juce::MemoryBlock& destData)
{
    juce::ValueTree state ("Za0State");
    state.setProperty ("version", 2, nullptr);
    state.setProperty ("master", masterVolume_->get(), nullptr);
    state.setProperty ("value", value_->get(), nullptr);
    state.setProperty ("windowScale", editorScale.load(), nullptr);
    if (cardFile_ != juce::File())
    {
        flushCard();     // the project then refers to an up-to-date card file
        state.setProperty ("card", cardFile_.getFullPathName(), nullptr);
        state.setProperty ("cardReadOnly", cardReadOnly_, nullptr);
    }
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

void Za0Processor::setStateInformation (const void* data, int sizeInBytes)
{
    auto state = juce::ValueTree::readFromData (data, static_cast<size_t> (sizeInBytes));
    // "Z1State": saved under the former name (settings of the standalone app, copied from Z1).
    if (! state.isValid() || ! (state.hasType ("Za0State") || state.hasType ("Z1State")))
        return;

    if (state.hasProperty ("master")) *masterVolume_ = float (state.getProperty ("master"));
    if (state.hasProperty ("value")) *value_ = float (state.getProperty ("value"));
    if (state.hasProperty ("windowScale"))
    {
        editorScale = juce::jlimit (kMinEditorScale, kMaxEditorScale, float (state.getProperty ("windowScale")));
        editorScaleRestored = true;     // an open editor applies it from its timer
    }

    juce::MemoryBlock ram;
    if (ram.fromBase64Encoding (state.getProperty ("ram").toString())
        && ram.getSize() == za0::machine::M1Machine::kRamSize)
    {
        std::vector<std::uint8_t> restored (static_cast<const std::uint8_t*> (ram.getData()),
                                           static_cast<const std::uint8_t*> (ram.getData()) + ram.getSize());
        stateRestored_ = ! isBlankMemory (restored);    // real data: an automatic factory load must not overwrite it
        {
            const juce::SpinLock::ScopedLockType lock (machineLock_);
            if (machine_)
            {
                machine_->ram() = restored;
                machine_->reset();     // power cycle with the restored battery RAM
                scheduleSelection (restored);
                lastLcdRevision_ = ~0u;
            }
            else
            {
                pendingRam_ = std::move (restored);    // no firmware yet: kept for when the ROM folder is set
            }
        }
        loadFactoryDataIfBlank();
    }

    if (const juce::String card = state.getProperty ("card").toString(); card.isNotEmpty())
    {
        juce::String error;
        insertCard (juce::File (card), bool (state.getProperty ("cardReadOnly", false)), error);
    }
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new Za0Processor();
}
