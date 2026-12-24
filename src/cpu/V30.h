// SPDX-License-Identifier: MIT
//
// NEC V30 (µPD70116) instruction-set core, as embedded in the V50 (µPD70216).
// Native mode only: 8086 + 80186 additions + NEC extensions (0F xx).
// The 8080 emulation mode (BRKEM) is not supported.
//
// Written from the public instruction-set documentation and validated against
// the SingleStepTests V20 suite (see tests/test_v30_singlestep.cpp).
#pragma once

#include <cstdint>

namespace za0::cpu {

/// Everything outside the CPU core: memory, I/O space and the interrupt controller.
class Bus
{
public:
    virtual ~Bus() = default;

    virtual std::uint8_t memRead8 (std::uint32_t address) = 0;
    virtual void memWrite8 (std::uint32_t address, std::uint8_t value) = 0;

    /// Word accesses at a physical address. `address` may be odd.
    virtual std::uint16_t memRead16 (std::uint32_t address)
    {
        return std::uint16_t (memRead8 (address) | (memRead8 ((address + 1) & 0xFFFFF) << 8));
    }
    virtual void memWrite16 (std::uint32_t address, std::uint16_t value)
    {
        memWrite8 (address, std::uint8_t (value));
        memWrite8 ((address + 1) & 0xFFFFF, std::uint8_t (value >> 8));
    }

    virtual std::uint8_t ioRead8 (std::uint16_t port) = 0;
    virtual void ioWrite8 (std::uint16_t port, std::uint8_t value) = 0;

    virtual std::uint16_t ioRead16 (std::uint16_t port)
    {
        return std::uint16_t (ioRead8 (port) | (ioRead8 (std::uint16_t (port + 1)) << 8));
    }
    virtual void ioWrite16 (std::uint16_t port, std::uint16_t value)
    {
        ioWrite8 (port, std::uint8_t (value));
        ioWrite8 (std::uint16_t (port + 1), std::uint8_t (value >> 8));
    }

    /// INTA cycle: returns the vector number of the interrupt being acknowledged.
    virtual std::uint8_t interruptAcknowledge() { return 0; }
};

class V30
{
public:
    // Register indices, Intel order (NEC names in comments).
    enum Reg16 { AX, CX, DX, BX, SP, BP, SI, DI };     // AW CW DW BW SP BP IX IY
    enum Seg   { ES, CS, SS, DS };                      // DS1 PS SS DS0

    enum Flag : std::uint16_t
    {
        CF = 0x0001, PF = 0x0004, AF = 0x0010, ZF = 0x0040, SF = 0x0080,
        TF = 0x0100, IF = 0x0200, DF = 0x0400, OF = 0x0800, MD = 0x8000
    };

    explicit V30 (Bus& bus);

    /// Hardware reset: CS:IP = FFFF:0000, flags cleared, queue empty.
    void reset();

    /// Executes one instruction (or services one pending interrupt) and returns the clock cycles used.
    int step();

    /// Runs until at least `cycles` clocks have elapsed. Returns the clocks actually executed.
    std::int64_t run (std::int64_t cycles);

    // Interrupt inputs.
    void setIntr (bool asserted) noexcept { intr_ = asserted; }
    void raiseNmi() noexcept { nmiPending_ = true; }
    bool isHalted() const noexcept { return halted_; }
    /// True if the last step() serviced an interrupt instead of executing an instruction.
    bool lastStepWasInterrupt() const noexcept { return lastWasInterrupt_; }

    // Register access (also used by tests and debugger).
    std::uint16_t reg (int r) const noexcept { return r_[r & 7]; }
    void setReg (int r, std::uint16_t v) noexcept { r_[r & 7] = v; }
    std::uint16_t seg (int s) const noexcept { return s_[s & 3]; }
    void setSeg (int s, std::uint16_t v) noexcept { s_[s & 3] = v; }
    std::uint16_t ip() const noexcept { return ip_; }
    void setIp (std::uint16_t v) noexcept { ip_ = v; }
    std::uint16_t flags() const noexcept;
    void setFlags (std::uint16_t v) noexcept;

    std::uint64_t totalCycles() const noexcept { return totalCycles_; }

private:
    // --- memory helpers (segment:offset, offset wraps inside the segment) ---
    static std::uint32_t phys (std::uint16_t s, std::uint16_t o) noexcept
    {
        return ((std::uint32_t (s) << 4) + o) & 0xFFFFF;
    }
    std::uint8_t rd8 (int s, std::uint16_t o) { return bus_.memRead8 (phys (s_[s], o)); }
    void wr8 (int s, std::uint16_t o, std::uint8_t v) { bus_.memWrite8 (phys (s_[s], o), v); }
    std::uint16_t rd16 (int s, std::uint16_t o);
    void wr16 (int s, std::uint16_t o, std::uint16_t v);

    std::uint8_t fetch8() { return bus_.memRead8 (phys (s_[CS], ip_++)); }
    std::uint16_t fetch16() { const auto lo = fetch8(); return std::uint16_t (lo | (fetch8() << 8)); }

    void push (std::uint16_t v);
    std::uint16_t pop();

    // --- byte registers: 0..3 = low byte of AX..BX, 4..7 = high byte ---
    std::uint8_t reg8 (int r) const noexcept { return r < 4 ? std::uint8_t (r_[r]) : std::uint8_t (r_[r - 4] >> 8); }
    void setReg8 (int r, std::uint8_t v) noexcept
    {
        if (r < 4) r_[r] = std::uint16_t ((r_[r] & 0xFF00) | v);
        else       r_[r - 4] = std::uint16_t ((r_[r - 4] & 0x00FF) | (v << 8));
    }

    // --- ModR/M decoding ---
    struct ModRM
    {
        int mod = 0, reg = 0, rm = 0;
        int seg = DS;               // effective segment for memory operands
        std::uint16_t ea = 0;       // effective address offset
        bool isReg() const noexcept { return mod == 3; }
    };
    ModRM decodeModRM();
    std::uint8_t getRM8 (const ModRM& m) { return m.isReg() ? reg8 (m.rm) : rd8 (m.seg, m.ea); }
    std::uint16_t getRM16 (const ModRM& m) { return m.isReg() ? r_[m.rm] : rd16 (m.seg, m.ea); }
    void setRM8 (const ModRM& m, std::uint8_t v) { if (m.isReg()) setReg8 (m.rm, v); else wr8 (m.seg, m.ea, v); }
    void setRM16 (const ModRM& m, std::uint16_t v) { if (m.isReg()) r_[m.rm] = v; else wr16 (m.seg, m.ea, v); }
    int defaultSeg (int s) const noexcept { return segOverride_ >= 0 ? segOverride_ : s; }

    // --- ALU ---
    template <int W> std::uint32_t alu (int op, std::uint32_t a, std::uint32_t b);
    template <int W> std::uint32_t inc (std::uint32_t a);
    template <int W> std::uint32_t dec (std::uint32_t a);
    template <int W> std::uint32_t shift (int op, std::uint32_t v, unsigned count);
    template <int W> void setSZP (std::uint32_t res) noexcept;
    template <int W> void mul (int op, std::uint32_t src);          // 4..7 = MUL IMUL DIV IDIV
    bool condition (int cc) const noexcept;

    // --- instruction groups ---
    void execute (std::uint8_t op);
    void executeExtended();
    void stringOp (std::uint8_t op);
    void interrupt (std::uint8_t vector);
    void divideError();

    void daa(); void das(); void aaa(); void aas();

    void clk (int n) noexcept { cycles_ += n; }

    Bus& bus_;
    std::uint16_t r_[8] {};
    std::uint16_t s_[4] {};
    std::uint16_t ip_ = 0;

    // Flags stored unpacked for speed.
    bool cf_ = false, pf_ = false, af_ = false, zf_ = false, sf_ = false;
    bool tf_ = false, if_ = false, df_ = false, of_ = false;

    // Decoder state for the current instruction.
    int segOverride_ = -1;
    enum Rep { RepNone, RepE, RepNE, RepC, RepNC } rep_ = RepNone;
    std::uint16_t instrStart_ = 0;     // IP of the first prefix byte

    bool intr_ = false;
    bool nmiPending_ = false;
    bool halted_ = false;
    bool inhibitIrq_ = false;          // one-instruction interrupt shadow (STI, MOV/POP sreg)
    bool lastWasInterrupt_ = false;

    int cycles_ = 0;
    std::uint64_t totalCycles_ = 0;
};

} // namespace za0::cpu
