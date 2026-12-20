// SPDX-License-Identifier: MIT
#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include "machine/M1Machine.h"
#include "ui/DisplayState.h"
#include "rom/PcmRom.h"
#include "rom/RomSet.h"

#include <array>
#include <atomic>
#include <memory>

class Z1Processor final : public juce::AudioProcessor
{
public:
    Z1Processor();
    ~Z1Processor() override;

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using AudioProcessor::processBlock;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return "Z1"; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return true; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 0.0; }

    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return "Z1"; }
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock& destData) override;
    void setStateInformation (const void* data, int sizeInBytes) override;

    // --- ROMs ---
    /// ~/Library/Application Support/Zazart/Z1 (settings, preferences, ROMs).
    static juce::File supportDirectory();
    /// Default folder of the user-supplied ROM dumps: <support>/roms (or its "korgm1" subfolder).
    static juce::File defaultRomDirectory();
    /// Machine-wide preferences (ROM folder chosen with SYSTEM), shared by all instances.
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
    bool readDisplay (Z1DisplayState& out, std::uint32_t& sequence) const;

    // --- card slot (message thread) ---
    /// Inserts a 32 KiB RAM card image (created empty if the file does not exist).
    bool insertCard (const juce::File& file, juce::String& error);
    /// Ejects the card and writes its content back to its file.
    void ejectCard();
    bool hasCard() const { return cardFile_ != juce::File(); }
    juce::File getCardFile() const { return cardFile_; }

    juce::AudioParameterFloat& masterVolume() noexcept { return *masterVolume_; }

    /// Editor window scale (saved with the state).
    float editorScale = 0.75f;

    /// Clears the memory and reloads the factory data from an ALL DATA SysEx file
    /// (runs in the background; `done` is called on the message thread).
    void factoryReset (const juce::File& syx, std::function<void (juce::String error)> done);
    /// True while a factory reset (manual or automatic) is running.
    bool isLoadingFactoryData() const noexcept { return loadingFactoryData_.load(); }
    /// Factory data file for the automatic first load: M1preld.syx (any case) at the root of
    /// the support folder (Zazart/Z1, next to the settings), not in the ROM folder.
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
    void renderHost (float* left, float* right, int n, int hostOffset, int hostEnd, const juce::MidiBuffer& midi);
    /// Runs the machine for `n` sound chip samples, appending the stereo mix to the FIFO.
    void renderInternal (int n);
    void midiOutByte (std::uint8_t b);

    juce::File romDirectory_;
    juce::File cardFile_;
    juce::AudioParameterFloat* masterVolume_ = nullptr;
    float lastGain_ = 1.0f;
    std::unique_ptr<z1::FirmwareImage> firmware_;
    std::unique_ptr<z1::PcmRom> pcm_;
    juce::String romStatus_;

    std::unique_ptr<z1::machine::M1Machine> machine_;
    juce::SpinLock machineLock_;
    double sampleRate_ = 44100.0;

    // Sound chips (31.25 kHz) -> host rate. Sized in prepareToPlay; the host block is
    // processed in slices of at most kMaxSlice samples so that nothing allocates.
    static constexpr int kMaxSlice = 1024;
    // Gain from the MDE outputs (DAC full scale = 1) to the host (H51, calibrated in phase 8).
    static constexpr float kOutputGain = 1.0f;
    double ratio_ = 1.0;                                // sound chip samples per host sample
    std::array<std::vector<float>, z1::sound::SoundChips::kBuses> buses_;
    std::array<std::vector<float>, 2> fifo2_;           // stereo mix waiting for the resampler
    int fifoCount_ = 0;
    std::array<juce::WindowedSincInterpolator, 2> resamplers_;

    // UI -> audio thread commands
    juce::AbstractFifo fifo_ { 512 };
    std::array<Command, 512> commands_ {};
    juce::SpinLock pushLock_;                          // several UI threads may push
    std::array<std::uint64_t, 64> switchDownAt_ {};    // emulated clock of each press
    std::uint64_t pendingRelease_ = 0;                 // switches waiting for the minimum hold time

    // audio -> UI display snapshot (double buffer)
    std::array<Z1DisplayState, 2> display_ {};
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

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (Z1Processor)
};
