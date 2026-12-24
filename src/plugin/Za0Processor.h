// SPDX-License-Identifier: MIT
#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include "machine/M1Machine.h"
#include "ui/DisplayState.h"
#include "rom/PcmRom.h"
#include "rom/RomSet.h"
#include "sound/Resampler.h"

#include <array>
#include <atomic>
#include <memory>

class Za0Processor final : public juce::AudioProcessor
{
public:
    Za0Processor();
    ~Za0Processor() override;

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using AudioProcessor::processBlock;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return "ZA0"; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return true; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 0.0; }

    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return "ZA0"; }
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock& destData) override;
    void setStateInformation (const void* data, int sizeInBytes) override;

    // --- ROMs ---
    /// ~/Library/Application Support/Zazart/ZA0 (settings, preferences, ROMs).
    static juce::File supportDirectory();
    /// Default folder of the user-supplied ROM dumps: <support>/roms (or its "korgm1" subfolder).
    static juce::File defaultRomDirectory();
    /// Machine-wide preferences (ROM folder chosen with SYSTEM, last window scale), shared by
    /// all instances.
    static std::unique_ptr<juce::PropertiesFile> preferences();
    juce::File getRomDirectory() const { return romDirectory_; }
    void setRomDirectory (const juce::File& dir);
    bool isFirmwareLoaded() const noexcept { return firmware_ != nullptr; }
    bool isPcmLoaded() const noexcept { return pcm_ != nullptr; }
    juce::String getRomStatus() const { return romStatus_; }

    // --- front panel (any thread, lock-free) ---
    void panelSwitch (int code, bool pressed) { push ({ Command::Switch, code, pressed ? 1 : 0 }); }
    void panelKey (int note, int velocity)    { push ({ Command::Key, note, velocity }); }
    void panelDamper (bool pressed)           { push ({ Command::Damper, 0, pressed ? 1 : 0 }); }
    void panelAdc (int channel, int value)    { push ({ Command::Adc, channel, value }); }
    /// Latest display snapshot. Returns false if nothing changed since `sequence`.
    bool readDisplay (Za0DisplayState& out, std::uint32_t& sequence) const;

    // --- card slot (message thread) ---
    /// Inserts a 32 KiB card image. A RAM card is created blank if the file does not exist and
    /// its changes are written back to the file; a ROM card (`readOnly`, or a file without write
    /// access) must exist and is never written.
    bool insertCard (const juce::File& file, bool readOnly, juce::String& error);
    /// Ejects the card, writing a modified RAM card back to its file.
    void ejectCard();
    /// Writes a modified RAM card back to its file without ejecting it.
    void flushCard();
    bool hasCard() const { return cardFile_ != juce::File(); }
    bool isCardReadOnly() const { return cardReadOnly_; }
    juce::File getCardFile() const { return cardFile_; }

    juce::AudioParameterFloat& masterVolume() noexcept { return *masterVolume_; }
    /// Joystick X (pitch bend) and Y (+ vibrato, - VDF modulation), -1..1; VALUE slider, 0..1.
    juce::AudioParameterFloat& joystickX() noexcept { return *joystickX_; }
    juce::AudioParameterFloat& joystickY() noexcept { return *joystickY_; }
    juce::AudioParameterFloat& valueSlider() noexcept { return *value_; }

    static constexpr float kMinEditorScale = 0.5f, kMaxEditorScale = 2.0f;
    /// Editor window scale: saved with the state. A new instance starts with the last scale
    /// chosen by the user in any instance (preferences).
    std::atomic<float> editorScale { 0.75f };
    /// Set when a restored state changes editorScale, for an editor that is already open.
    std::atomic<bool> editorScaleRestored { false };
    /// Makes `scale` the default of new instances (message thread).
    static void saveDefaultEditorScale (float scale);

    /// Clears the memory and reloads the factory data from an ALL DATA SysEx file
    /// (runs in the background; `done` is called on the message thread).
    void factoryReset (const juce::File& syx, std::function<void (juce::String error)> done);
    /// True while a factory reset (manual or automatic) is running.
    bool isLoadingFactoryData() const noexcept { return loadingFactoryData_.load(); }
    /// Factory data file for the automatic first load: M1preld.syx (any case) at the root of
    /// the support folder (Zazart/ZA0, next to the settings), not in the ROM folder.
    static juce::File findFactoryData();

private:
    struct Command
    {
        enum Type { Switch, Key, Damper, Adc } type;
        int a = 0, b = 0;
    };

    void loadRoms();
    /// Starts the automatic factory load when the memory is blank and M1preld.syx is found.
    void loadFactoryDataIfBlank();
    /// All zero, or every program and combination still at "Init Prog" / "Init Combi".
    static bool isBlankMemory (const std::vector<std::uint8_t>& ram);
    /// Runs the factory reset procedure on a private machine, then installs its RAM.
    /// `automatic`: skipped if a saved state was restored in the meantime.
    void startFactoryReset (std::vector<std::uint8_t> sysex, bool automatic, std::function<void (juce::String)> done);
    void createMachine (const std::vector<std::uint8_t>* ram);
    void push (const Command& c);
    void applyCommands();
    void publishDisplay();
    /// Renders `n` host samples into `left`/`right`, feeding the MIDI events of `midi`
    /// whose positions are in [hostOffset, hostEnd) at their emulated time.
    /// `outs[2]`/`outs[3]` (outputs 3 and 4) may be null when the auxiliary bus is disabled.
    void renderHost (float* const* outs, int n, int hostOffset, int hostEnd, const juce::MidiBuffer& midi);
    /// Runs the machine for `n` sound chip samples, appending the four outputs to the FIFO.
    void renderInternal (int n);
    /// Sends the joystick and VALUE parameters to the ADC when they changed.
    void applyControlParameters();
    /// After a power cycle with a restored memory, re-selects the program or combination
    /// it was on (the firmware boots on 00) by pressing the panel keys. Lock held.
    void scheduleSelection (const std::vector<std::uint8_t>& ram);
    void runSelectionScript();
    void midiOutByte (std::uint8_t b);

    juce::File romDirectory_;
    juce::File cardFile_;
    bool cardReadOnly_ = false;
    juce::AudioParameterFloat* masterVolume_ = nullptr;
    juce::AudioParameterFloat* joystickX_ = nullptr;
    juce::AudioParameterFloat* joystickY_ = nullptr;
    juce::AudioParameterFloat* value_ = nullptr;
    std::array<int, 3> lastAdc_ { -1, -1, -1 };        // pitch, modulation, VALUE codes last sent
    float lastGain_ = 1.0f;
    std::unique_ptr<za0::FirmwareImage> firmware_;
    std::unique_ptr<za0::PcmRom> pcm_;
    juce::String romStatus_;

    std::unique_ptr<za0::machine::M1Machine> machine_;
    juce::SpinLock machineLock_;
    double sampleRate_ = 44100.0;

    // Sound chips (31.25 kHz) -> host rate. Sized in prepareToPlay; the host block is
    // processed in slices of at most kMaxSlice samples so that nothing allocates.
    static constexpr int kMaxSlice = 1024;
    // Line output level: DAC full scale (±1) = +6 dBFS in the host, before MASTER VOLUME. The
    // instrument keeps a large headroom at the DAC (H51): a 4-note chord peaks around -14 dBFS
    // there. The gain after the DAC is analog and has no reference, so it is set for usual
    // plug-in levels; only the loudest programs with many voices go over 0 dBFS (float, no clip).
    static constexpr float kOutputGain = 2.0f;
    double ratio_ = 1.0;                                // sound chip samples per host sample
    std::array<std::vector<float>, za0::sound::SoundChips::kBuses> buses_;
    std::array<std::vector<float>, 4> fifo_;            // outputs 1-4 waiting for the resampler
    int fifoCount_ = 0;
    za0::sound::Resampler resampler_;                    // outputs 1-4 in lockstep

    // UI -> audio thread commands
    juce::AbstractFifo commandFifo_ { 512 };
    std::array<Command, 512> commands_ {};
    juce::SpinLock pushLock_;                          // several UI threads may push
    std::array<std::uint64_t, 64> switchDownAt_ {};    // emulated clock of each press
    std::uint64_t pendingRelease_ = 0;                 // switches waiting for the minimum hold time

    struct ScriptStep { double at; int code; bool down; };   // at: seconds after the power cycle
    std::array<ScriptStep, 6> script_ {};
    int scriptSize_ = 0, scriptPos_ = 0;
    std::uint64_t scriptStart_ = 0;

    // audio -> UI display snapshot (double buffer)
    std::array<Za0DisplayState, 2> display_ {};
    std::atomic<int> displayIndex_ { 0 };
    std::atomic<std::uint32_t> displaySequence_ { 0 };
    std::uint32_t lastLcdRevision_ = 0;
    std::uint16_t lastLeds_ = 0;

    // MIDI OUT parsing (audio thread)
    juce::MidiBuffer* midiOutTarget_ = nullptr;
    int midiOutSample_ = 0;
    std::vector<std::uint8_t> midiOutMessage_;
    int midiOutExpected_ = 0;
    std::uint8_t midiOutRunning_ = 0;

    juce::ThreadPool pool_ { 1 };
    std::atomic<bool> loadingFactoryData_ { false };
    std::atomic<bool> stateRestored_ { false };     // a memory with real data was restored
    std::vector<std::uint8_t> pendingRam_;          // memory restored before any firmware was loaded

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (Za0Processor)
};
