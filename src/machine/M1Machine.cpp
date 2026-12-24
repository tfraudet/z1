// SPDX-License-Identifier: MIT
#include "M1Machine.h"

#include <algorithm>

namespace za0::machine {

namespace {
constexpr std::uint32_t kFirmwareDataSegment = 0xF75C0;    // F75C:0000
constexpr std::uint32_t kKeyTable = kFirmwareDataSegment + 0x24;
constexpr std::uint32_t kVelocityTable = kFirmwareDataSegment + 0xA4;
constexpr std::uint32_t kCardBase = 0x50000;
} // namespace

// ===========================================================================
// KeyScanner
// ===========================================================================
void KeyScanner::loadTables (const FirmwareImage& fw)
{
    keyCodes_.fill (-1);
    for (int code = 0; code < 128; ++code)
    {
        const auto note = fw.readPhysical (kKeyTable + std::uint32_t (code));
        if (note < 128) keyCodes_[note] = std::int16_t (code);
        velocity_[std::size_t (code)] = fw.readPhysical (kVelocityTable + std::uint32_t (code));
    }
}

int KeyScanner::keyCode (int note) const noexcept
{
    return note >= 0 && note < 128 ? keyCodes_[std::size_t (note)] : -1;
}

std::uint8_t KeyScanner::timeForVelocity (int velocity) const noexcept
{
    // The table decreases with time (slower strike = lower velocity).
    std::uint8_t best = 0;
    for (int t = 0; t < 128; ++t)
        if (velocity_[std::size_t (t)] >= velocity) best = std::uint8_t (t);
    return best;
}

void KeyScanner::keyDown (int note, int velocity)
{
    const int code = keyCode (note);
    if (code < 0) return;
    fifo_.push_back ({ std::uint8_t (code | 0x80), timeForVelocity (velocity < 1 ? 1 : velocity) });
}

void KeyScanner::keyUp (int note)
{
    const int code = keyCode (note);
    if (code < 0) return;
    fifo_.push_back ({ std::uint8_t (code), 0x40 });
}

std::uint8_t KeyScanner::read (int reg)
{
    switch (reg)
    {
        case 0: return fifo_.empty() ? 0 : fifo_.front().key;
        case 1:
        {
            if (fifo_.empty()) return 0;
            const auto t = fifo_.front().time;
            fifo_.pop_front();     // reading the second byte consumes the event
            return t;
        }
        case 2: return fifo_.empty() ? 0 : 1;
        default: return regs_[std::size_t (reg & 7)];
    }
}

void KeyScanner::write (int reg, std::uint8_t v)
{
    regs_[std::size_t (reg & 7)] = v;
    if (reg == 4 && v == 0) fifo_.clear();    // 0808: reset
}

// ===========================================================================
// M1Machine
// ===========================================================================
M1Machine::M1Machine (const FirmwareImage& firmware)
    : fw_ (firmware), v50_ (*this)
{
    scanner_.loadTables (fw_);
    v50_.scu().setTxCallback ([this] (std::uint8_t b) { if (midiOut_) midiOut_ (b); });

    adc_.fill (0);
    adc_[AdcPitch] = 0x80;          // joystick at rest
    adc_[AdcModulation] = 0x80;
    adc_[AdcBattery] = 0xA8;        // 80-CD = battery OK (check at E1EF6)
    reset();
}

void M1Machine::reset()
{
    ppi_.fill (0);
    lcdReadLatch_ = 0;
    leds_ = 0;
    lcd_.reset();
    scanner_.reset();
    tg_.fill (0);
    vdf_.fill (0);
    mde_.fill (0);
    sound_.reset();
    mdeUnit_.reset();
    outputStage_.reset();
    clockDebt_ = 0;
    adcResult_ = 0;
    v50_.reset();
    updateIrqs();
}

void M1Machine::clearRam()
{
    std::fill (ram_.begin(), ram_.end(), std::uint8_t (0));
}

void M1Machine::insertCard (std::vector<std::uint8_t> image, bool writable)
{
    image.resize (kCardSize, 0xFF);
    card_ = std::move (image);
    cardSaved_ = card_;
    cardWritable_ = writable;
}

void M1Machine::removeCard()
{
    card_.clear();
    cardSaved_.clear();
    cardWritable_ = false;
}

std::uint32_t M1Machine::pc() const noexcept
{
    auto& cpu = const_cast<cpu::V50&> (v50_).cpu();
    return ((std::uint32_t (cpu.seg (cpu::V30::CS)) << 4) + cpu.ip()) & 0xFFFFF;
}

std::uint8_t M1Machine::peek (std::uint32_t a) const noexcept
{
    a &= 0xFFFFF;
    if (a < kRamSize) return ram_[a];
    if (a >= FirmwareImage::kBase) return fw_.readPhysical (a);
    if (a >= kCardBase && a < kCardBase + 2 * kCardSize && ! (a & 1) && ! card_.empty()) return card_[(a - kCardBase) >> 1];
    return 0xFF;
}

std::int64_t M1Machine::run (std::int64_t clocks)
{
    updateIrqs();     // inputs may have changed from the UI since the last slice
    const auto done = v50_.run (clocks);
    clock_ += std::uint64_t (done);
    return done;
}

void M1Machine::setSoundRoms (const PcmRom* pcm)
{
    if (pcm != nullptr && pcm->isValid())
        sound_.setRoms (pcm->words().data(), pcm->words().size(), pcm->maskRom().data());
    else
        sound_.setRoms (nullptr, 0, nullptr);
}

void M1Machine::render (int samples, float* const* outputs, float* const* buses)
{
    // Register writes take effect at the end of the CPU slice: 8 samples = 256 us.
    constexpr int kChunk = 8;
    constexpr int kBuses = sound::SoundChips::kBuses;
    float chunk[kBuses][kChunk];
    float* bus[kBuses] { chunk[0], chunk[1], chunk[2], chunk[3] };
    for (int done = 0; done < samples;)
    {
        const int n = std::min (kChunk, samples - done);
        clockDebt_ += std::int64_t (n) * sound::SoundChips::kClocksPerSample;
        while (clockDebt_ > 0) clockDebt_ -= run (clockDebt_);
        sound_.render (n, bus);
        for (int i = 0; i < n; ++i)
        {
            float in[kBuses], out[sound::Mde::kOutputs];
            for (int b = 0; b < kBuses; ++b)
            {
                in[b] = chunk[b][i] * kMdeInputGain;
                if (buses != nullptr) buses[b][done + i] = chunk[b][i];
            }
            mdeUnit_.process (in, out);
            outputStage_.process (out);
            for (int o = 0; o < sound::Mde::kOutputs; ++o) outputs[o][done + i] = out[o];
        }
        done += n;
    }
}

int M1Machine::step()
{
    updateIrqs();
    const auto done = v50_.run (1);
    clock_ += std::uint64_t (done);
    return int (done);
}

void M1Machine::setSwitch (int code, bool pressed)
{
    const int col = code >> 3, row = code & 7;
    if (col < 0 || col >= kSwitchColumns || row >= kSwitchRows) return;
    auto& r = switchRows_[std::size_t (col)];
    r = std::uint8_t (pressed ? (r | (1 << row)) : (r & ~(1 << row)));
}

bool M1Machine::switchPressed (int code) const noexcept
{
    const int col = code >> 3, row = code & 7;
    if (col < 0 || col >= kSwitchColumns || row >= kSwitchRows) return false;
    return (switchRows_[std::size_t (col)] >> row) & 1;
}

void M1Machine::updateIrqs()
{
    v50_.setExternalIrq (3, scanner_.irq());
}

// --- memory --------------------------------------------------------------------
std::uint8_t M1Machine::memRead8 (std::uint32_t a)
{
    std::uint8_t v = 0xFF;
    if (a < kRamSize) v = ram_[a];
    else if (a >= FirmwareImage::kBase) v = fw_.readPhysical (a);
    else if (a >= kCardBase && a < kCardBase + 2 * kCardSize)
    {
        // 8-bit card on D0-D7, SA0 = A1: card byte n at 50000 + 2n.
        if (! (a & 1) && ! card_.empty()) v = card_[(a - kCardBase) >> 1];
    }
    if (probe_) probe_->memAccess (a, v, false);
    return v;
}

void M1Machine::memWrite8 (std::uint32_t a, std::uint8_t v)
{
    if (probe_) probe_->memAccess (a, v, true);
    if (a < kRamSize) ram_[a] = v;
    else if (a >= kCardBase && a < kCardBase + 2 * kCardSize)
    {
        if (! (a & 1) && cardWritable_) card_[(a - kCardBase) >> 1] = v;
    }
}

// --- I/O -------------------------------------------------------------------------
std::uint8_t M1Machine::ioRead8 (std::uint16_t p)
{
    std::uint8_t v = 0xFF;
    if (onSoundRead && ((p >= 0x0200 && p < 0x0510) || (p >= 0x1000 && p < 0x1400))) v = onSoundRead (p);
    else if (p >= 0x0200 && p < 0x0500) v = 0x00;                    // VDF: never busy (H13)
    else if (p >= 0x0500 && p < 0x0510) v = 0x00;                    // MDE
    else if (p >= 0x0800 && p < 0x0810) { v = scanner_.read ((p >> 1) & 7); updateIrqs(); }
    else if (p >= 0x0900 && p < 0x0A00) v = adcResult_;
    else if (p >= 0x0A00 && p < 0x0A10) v = ppiRead ((p >> 1) & 7);
    else if (p >= 0x1000 && p < 0x1400) v = sound_.read (p);         // TG: voice status (H30), never busy
    if (probe_) probe_->ioAccess (p, v, false);
    return v;
}

void M1Machine::ioWrite8 (std::uint16_t p, std::uint8_t v)
{
    if (probe_) probe_->ioAccess (p, v, true);

    if (p >= 0x0200 && p < 0x0500)
    {
        vdf_[(p - 0x200) >> 1] = v;
        sound_.write (p, v);
        if (onSoundWrite) onSoundWrite (p, v);
    }
    else if (p >= 0x0500 && p < 0x0510)
    {
        mde_[(p >> 1) & 7] = v;
        mdeUnit_.write (p, v);
        if (onSoundWrite) onSoundWrite (p, v);
    }
    else if (p >= 0x0800 && p < 0x0810) { scanner_.write ((p >> 1) & 7, v); updateIrqs(); }
    else if (p >= 0x0A00 && p < 0x0A10) ppiWrite ((p >> 1) & 7, v);
    else if (p >= 0x1000 && p < 0x1400)
    {
        tg_[(p - 0x1000) >> 1] = v;
        sound_.write (p, v);
        if (onSoundWrite) onSoundWrite (p, v);
    }
}

// --- PPI CXD1095Q ----------------------------------------------------------------
// Port A: PA0-2 switch column, PA3-5 ADC channel, PA6 ADC start, PA7 sound reset (H22)
// Port B: PB0-5 switch rows (active low), PB6 card slot (0 = card inserted), PB7 damper (0 = pressed)
// Port C: LEDs, PC0-2 = group select (active low), PC3-7 = data
// Port D: LCD data
// Port E: PE0 RS, PE1 R/W, PE2 E, PE3 PCM card present (input)
// Reg 6: direction of PA-PD nibbles (1 = input), reg 7: direction of PE bits.
std::uint8_t M1Machine::ppiRead (int reg)
{
    switch (reg)
    {
        case 0: return ppi_[0];
        case 1:
        {
            const int col = ppi_[0] & 7;
            const std::uint8_t pressed = col < kSwitchColumns ? switchRows_[std::size_t (col)] : 0;
            std::uint8_t v = std::uint8_t (~pressed & 0x3F);
            if (card_.empty()) v |= 0x40;
            if (! damper_) v |= 0x80;
            return v;
        }
        case 2: return ppi_[2];
        case 3:
        {
            const bool input = (ppi_[6] & 0xC0) != 0;
            const bool rw = (ppi_[4] & 2) != 0, e = (ppi_[4] & 4) != 0;
            if (input && rw && e) return lcdReadLatch_;    // value latched by the LCD read cycle
            return ppi_[3];
        }
        case 4: return std::uint8_t (ppi_[4] & 0x07);    // PE3 = 0: no PCM card
        default: return ppi_[std::size_t (reg)];
    }
}

void M1Machine::ppiWrite (int reg, std::uint8_t v)
{
    const std::uint8_t old = ppi_[std::size_t (reg)];
    switch (reg)
    {
        case 0:
            ppi_[0] = v;
            if ((v & 0x40) && ! (old & 0x40)) adcResult_ = adc_[std::size_t ((v >> 3) & 7)];   // START
            break;
        case 2:
        {
            ppi_[2] = v;
            for (int g = 0; g < 3; ++g)
                if (! (v & (1 << g)) && (v & 7) == (7 & ~(1 << g)))
                    leds_ = std::uint16_t ((leds_ & ~(0x1F << (5 * g))) | ((v >> 3) << (5 * g)));
            break;
        }
        case 4:
        {
            ppi_[4] = v;
            const bool rs = (v & 1) != 0, rw = (v & 2) != 0;
            const bool eNow = (v & 4) != 0, eOld = (old & 4) != 0;
            if (eNow && ! eOld && rw) lcdReadLatch_ = lcd_.read (rs);               // read cycle on E rising
            if (! eNow && eOld && ! (old & 2)) lcd_.write ((old & 1) != 0, ppi_[3]);   // write on E falling
            break;
        }
        default:
            ppi_[std::size_t (reg)] = v;
            break;
    }
}

} // namespace za0::machine
