// SPDX-License-Identifier: MIT
#include "cpu/V30.h"

namespace za0::cpu {

// Clock costs are an approximation of the V30 timings (16-bit bus, no wait states):
// a base cost per instruction, +2 for an effective-address calculation and +4 per
// data bus cycle. Prefetch is assumed to be fully overlapped. See doc/re/hypotheses.md (H9).
namespace {
constexpr int kBusCycle = 4;
constexpr int kEaCycles = 2;

constexpr bool parity (std::uint32_t v) noexcept
{
    v &= 0xFF;
    v ^= v >> 4; v ^= v >> 2; v ^= v >> 1;
    return (v & 1) == 0;
}

template <int W> constexpr std::uint32_t maskOf() { return W == 8 ? 0xFFu : 0xFFFFu; }
template <int W> constexpr std::uint32_t signOf() { return W == 8 ? 0x80u : 0x8000u; }
} // namespace

V30::V30 (Bus& bus) : bus_ (bus)
{
    reset();
}

void V30::reset()
{
    for (auto& r : r_) r = 0;
    s_[ES] = s_[SS] = s_[DS] = 0;
    s_[CS] = 0xFFFF;
    ip_ = 0;
    setFlags (0);
    intr_ = nmiPending_ = halted_ = inhibitIrq_ = false;
    segOverride_ = -1;
    rep_ = RepNone;
}

std::uint16_t V30::flags() const noexcept
{
    return std::uint16_t (0xF002u
                          | (cf_ ? CF : 0) | (pf_ ? PF : 0) | (af_ ? AF : 0) | (zf_ ? ZF : 0)
                          | (sf_ ? SF : 0) | (tf_ ? TF : 0) | (if_ ? IF : 0) | (df_ ? DF : 0)
                          | (of_ ? OF : 0));
}

void V30::setFlags (std::uint16_t v) noexcept
{
    cf_ = v & CF; pf_ = v & PF; af_ = v & AF; zf_ = v & ZF; sf_ = v & SF;
    tf_ = v & TF; if_ = v & IF; df_ = v & DF; of_ = v & OF;
}

// ---------------------------------------------------------------------------
// Memory helpers
// ---------------------------------------------------------------------------
std::uint16_t V30::rd16 (int s, std::uint16_t o)
{
    clk (kBusCycle);
    if (o == 0xFFFF) // word straddling the end of the segment wraps to offset 0
        return std::uint16_t (bus_.memRead8 (phys (s_[s], o)) | (bus_.memRead8 (phys (s_[s], 0)) << 8));
    return bus_.memRead16 (phys (s_[s], o));
}

void V30::wr16 (int s, std::uint16_t o, std::uint16_t v)
{
    clk (kBusCycle);
    if (o == 0xFFFF)
    {
        bus_.memWrite8 (phys (s_[s], o), std::uint8_t (v));
        bus_.memWrite8 (phys (s_[s], 0), std::uint8_t (v >> 8));
        return;
    }
    bus_.memWrite16 (phys (s_[s], o), v);
}

void V30::push (std::uint16_t v)
{
    r_[SP] = std::uint16_t (r_[SP] - 2);
    wr16 (SS, r_[SP], v);
}

std::uint16_t V30::pop()
{
    const auto v = rd16 (SS, r_[SP]);
    r_[SP] = std::uint16_t (r_[SP] + 2);
    return v;
}

V30::ModRM V30::decodeModRM()
{
    ModRM m;
    const auto b = fetch8();
    m.mod = b >> 6;
    m.reg = (b >> 3) & 7;
    m.rm = b & 7;
    if (m.mod == 3)
        return m;

    std::uint16_t ea = 0;
    int seg = DS;
    switch (m.rm)
    {
        case 0: ea = std::uint16_t (r_[BX] + r_[SI]); break;
        case 1: ea = std::uint16_t (r_[BX] + r_[DI]); break;
        case 2: ea = std::uint16_t (r_[BP] + r_[SI]); seg = SS; break;
        case 3: ea = std::uint16_t (r_[BP] + r_[DI]); seg = SS; break;
        case 4: ea = r_[SI]; break;
        case 5: ea = r_[DI]; break;
        case 6:
            if (m.mod == 0) ea = fetch16();
            else { ea = r_[BP]; seg = SS; }
            break;
        default: ea = r_[BX]; break;
    }

    if (m.mod == 1)      ea = std::uint16_t (ea + std::int8_t (fetch8()));
    else if (m.mod == 2) ea = std::uint16_t (ea + fetch16());

    m.ea = ea;
    m.seg = defaultSeg (seg);
    clk (kEaCycles);
    return m;
}

// ---------------------------------------------------------------------------
// ALU
// ---------------------------------------------------------------------------
template <int W>
void V30::setSZP (std::uint32_t res) noexcept
{
    zf_ = (res & maskOf<W>()) == 0;
    sf_ = (res & signOf<W>()) != 0;
    pf_ = parity (res);
}

template <int W>
std::uint32_t V30::alu (int op, std::uint32_t a, std::uint32_t b)
{
    constexpr auto mask = maskOf<W>();
    constexpr auto sign = signOf<W>();
    std::uint32_t r = 0;

    switch (op & 7)
    {
        case 0: // ADD
        case 2: // ADC
        {
            const std::uint32_t c = (op == 2 && cf_) ? 1 : 0;
            r = a + b + c;
            cf_ = r > mask;
            of_ = ((a ^ r) & (b ^ r) & sign) != 0;
            af_ = ((a ^ b ^ r) & 0x10) != 0;
            break;
        }
        case 3: // SBB
        case 5: // SUB
        case 7: // CMP
        {
            const std::uint32_t c = (op == 3 && cf_) ? 1 : 0;
            r = a - b - c;
            cf_ = (r & ~mask) != 0;
            of_ = ((a ^ b) & (a ^ r) & sign) != 0;
            af_ = ((a ^ b ^ r) & 0x10) != 0;
            break;
        }
        case 1: r = a | b; cf_ = of_ = af_ = false; break; // OR
        case 4: r = a & b; cf_ = of_ = af_ = false; break; // AND
        default: r = a ^ b; cf_ = of_ = af_ = false; break; // XOR
    }

    r &= mask;
    setSZP<W> (r);
    return r;
}

template <int W>
std::uint32_t V30::inc (std::uint32_t a)
{
    const std::uint32_t r = (a + 1) & maskOf<W>();
    of_ = r == signOf<W>();
    af_ = (r & 0xF) == 0;
    setSZP<W> (r);
    return r;
}

template <int W>
std::uint32_t V30::dec (std::uint32_t a)
{
    const std::uint32_t r = (a - 1) & maskOf<W>();
    of_ = a == signOf<W>();
    af_ = (a & 0xF) == 0;
    setSZP<W> (r);
    return r;
}

template <int W>
std::uint32_t V30::shift (int op, std::uint32_t v, unsigned count)
{
    constexpr auto mask = maskOf<W>();
    constexpr auto sign = signOf<W>();

    // The V30 does not mask the count (unlike the 80186).
    clk (int (count));
    if (count == 0)
        return v;

    for (unsigned i = 0; i < count; ++i)
    {
        switch (op & 7)
        {
            case 0: // ROL
                cf_ = (v & sign) != 0;
                v = ((v << 1) | (cf_ ? 1 : 0)) & mask;
                of_ = ((v & sign) != 0) != cf_;
                break;
            case 1: // ROR
                cf_ = (v & 1) != 0;
                v = (v >> 1) | (cf_ ? sign : 0);
                of_ = ((v ^ (v << 1)) & sign) != 0;
                break;
            case 2: // RCL
            {
                const bool c = cf_;
                cf_ = (v & sign) != 0;
                v = ((v << 1) | (c ? 1 : 0)) & mask;
                of_ = ((v & sign) != 0) != cf_;
                break;
            }
            case 3: // RCR
            {
                const bool c = cf_;
                cf_ = (v & 1) != 0;
                v = (v >> 1) | (c ? sign : 0);
                of_ = ((v ^ (v << 1)) & sign) != 0;
                break;
            }
            case 4: // SHL / SAL
            case 6:
                cf_ = (v & sign) != 0;
                v = (v << 1) & mask;
                of_ = ((v & sign) != 0) != cf_;
                break;
            case 5: // SHR
                of_ = (v & sign) != 0;
                cf_ = (v & 1) != 0;
                v >>= 1;
                break;
            default: // SAR
                cf_ = (v & 1) != 0;
                v = (v >> 1) | (v & sign);
                of_ = false;
                break;
        }
    }

    if ((op & 7) >= 4)
    {
        setSZP<W> (v);
        af_ = false;
    }
    return v;
}

template <int W>
void V30::mul (int op, std::uint32_t src)
{
    if constexpr (W == 8)
    {
        switch (op)
        {
            case 4: // MUL
            {
                const std::uint32_t r = (r_[AX] & 0xFF) * src;
                r_[AX] = std::uint16_t (r);
                cf_ = of_ = (r & 0xFF00) != 0;
                setSZP<8> (r);
                clk (21);
                break;
            }
            case 5: // IMUL
            {
                const std::int32_t r = std::int8_t (r_[AX]) * std::int8_t (src);
                r_[AX] = std::uint16_t (r);
                cf_ = of_ = r != std::int8_t (r);
                setSZP<8> (std::uint32_t (r));
                clk (33);
                break;
            }
            case 6: // DIV
            {
                clk (15);
                if (src == 0) { divideError(); return; }
                const std::uint32_t q = r_[AX] / src;
                if (q > 0xFF) { divideError(); return; }
                r_[AX] = std::uint16_t (q | ((r_[AX] % src) << 8));
                break;
            }
            default: // IDIV
            {
                clk (29);
                const std::int32_t a = std::int16_t (r_[AX]);
                const std::int32_t b = std::int8_t (src);
                if (b == 0) { divideError(); return; }
                const std::int32_t q = a / b;
                if (q > 127 || q < -127) { divideError(); return; }
                r_[AX] = std::uint16_t ((q & 0xFF) | ((a % b) & 0xFF) << 8);
                break;
            }
        }
    }
    else
    {
        switch (op)
        {
            case 4: // MUL
            {
                const std::uint32_t r = std::uint32_t (r_[AX]) * src;
                r_[AX] = std::uint16_t (r);
                r_[DX] = std::uint16_t (r >> 16);
                cf_ = of_ = r_[DX] != 0;
                setSZP<16> (r);
                clk (29);
                break;
            }
            case 5: // IMUL
            {
                const std::int32_t r = std::int32_t (std::int16_t (r_[AX])) * std::int16_t (src);
                r_[AX] = std::uint16_t (r);
                r_[DX] = std::uint16_t (std::uint32_t (r) >> 16);
                cf_ = of_ = r != std::int16_t (r);
                setSZP<16> (std::uint32_t (r));
                clk (41);
                break;
            }
            case 6: // DIV
            {
                clk (23);
                if (src == 0) { divideError(); return; }
                const std::uint32_t a = (std::uint32_t (r_[DX]) << 16) | r_[AX];
                const std::uint32_t q = a / src;
                if (q > 0xFFFF) { divideError(); return; }
                r_[AX] = std::uint16_t (q);
                r_[DX] = std::uint16_t (a % src);
                break;
            }
            default: // IDIV
            {
                clk (38);
                const std::int64_t a = std::int32_t ((std::uint32_t (r_[DX]) << 16) | r_[AX]);
                const std::int64_t b = std::int16_t (src);
                if (b == 0) { divideError(); return; }
                const std::int64_t q = a / b;
                if (q > 32767 || q < -32767) { divideError(); return; }
                r_[AX] = std::uint16_t (q);
                r_[DX] = std::uint16_t (a % b);
                break;
            }
        }
    }
}

bool V30::condition (int cc) const noexcept
{
    bool r;
    switch (cc >> 1)
    {
        case 0:  r = of_; break;
        case 1:  r = cf_; break;
        case 2:  r = zf_; break;
        case 3:  r = cf_ || zf_; break;
        case 4:  r = sf_; break;
        case 5:  r = pf_; break;
        case 6:  r = sf_ != of_; break;
        default: r = zf_ || (sf_ != of_); break;
    }
    return (cc & 1) ? ! r : r;
}

// The V30 differs from the 8086 for AL = 9A..9F with AF set: no high adjustment.
static bool bcdHighAdjust (std::uint8_t al, bool cf, bool af) noexcept
{
    return cf || al > 0x9F || (al > 0x99 && ! af);
}

void V30::daa()
{
    const std::uint8_t al = std::uint8_t (r_[AX]);
    const bool hi = bcdHighAdjust (al, cf_, af_);
    std::uint8_t r = al;

    if ((al & 0x0F) > 9 || af_) { r = std::uint8_t (r + 6); af_ = true; }
    else af_ = false;

    if (hi) r = std::uint8_t (r + 0x60);
    cf_ = hi;

    r_[AX] = std::uint16_t ((r_[AX] & 0xFF00) | r);
    setSZP<8> (r);
}

void V30::das()
{
    const std::uint8_t al = std::uint8_t (r_[AX]);
    const bool hi = bcdHighAdjust (al, cf_, af_);
    std::uint8_t r = al;

    if ((al & 0x0F) > 9 || af_) { r = std::uint8_t (r - 6); af_ = true; }
    else af_ = false;

    if (hi) r = std::uint8_t (r - 0x60);
    cf_ = hi;

    r_[AX] = std::uint16_t ((r_[AX] & 0xFF00) | r);
    setSZP<8> (r);
}

void V30::aaa()
{
    if ((r_[AX] & 0x0F) > 9 || af_)
    {
        const std::uint8_t al = std::uint8_t (r_[AX] + 6);
        const std::uint8_t ah = std::uint8_t ((r_[AX] >> 8) + 1);
        r_[AX] = std::uint16_t ((ah << 8) | al);
        af_ = cf_ = true;
    }
    else af_ = cf_ = false;
    r_[AX] &= 0xFF0F;
}

void V30::aas()
{
    if ((r_[AX] & 0x0F) > 9 || af_)
    {
        const std::uint8_t al = std::uint8_t (r_[AX] - 6);
        const std::uint8_t ah = std::uint8_t ((r_[AX] >> 8) - 1);
        r_[AX] = std::uint16_t ((ah << 8) | al);
        af_ = cf_ = true;
    }
    else af_ = cf_ = false;
    r_[AX] &= 0xFF0F;
}

// ---------------------------------------------------------------------------
// Interrupts
// ---------------------------------------------------------------------------
void V30::interrupt (std::uint8_t vector)
{
    push (flags());
    if_ = false;
    tf_ = false;
    push (s_[CS]);
    push (ip_);
    clk (2 * kBusCycle);
    ip_ = bus_.memRead16 (std::uint32_t (vector) * 4);
    s_[CS] = bus_.memRead16 (std::uint32_t (vector) * 4 + 2);
    clk (32);
    halted_ = false;
}

void V30::divideError()
{
    // The V30 pushes the address of the next instruction (like the 8086).
    interrupt (0);
}

// ---------------------------------------------------------------------------
// Main loop
// ---------------------------------------------------------------------------
int V30::step()
{
    cycles_ = 0;
    lastWasInterrupt_ = false;

    if (nmiPending_)
    {
        nmiPending_ = false;
        lastWasInterrupt_ = true;
        interrupt (2);
    }
    else if (intr_ && if_ && ! inhibitIrq_)
    {
        clk (2 * kBusCycle); // two INTA cycles
        lastWasInterrupt_ = true;
        interrupt (bus_.interruptAcknowledge());
    }
    else if (halted_)
    {
        clk (2);
    }
    else
    {
        inhibitIrq_ = false;
        segOverride_ = -1;
        rep_ = RepNone;
        instrStart_ = ip_;

        for (;;)
        {
            const auto op = fetch8();
            switch (op)
            {
                case 0x26: segOverride_ = ES; clk (2); continue;
                case 0x2E: segOverride_ = CS; clk (2); continue;
                case 0x36: segOverride_ = SS; clk (2); continue;
                case 0x3E: segOverride_ = DS; clk (2); continue;
                case 0xF0: case 0xF1: clk (2); continue;            // LOCK (BUSLOCK), F1 = alias
                case 0xF2: rep_ = RepNE; clk (2); continue;
                case 0xF3: rep_ = RepE;  clk (2); continue;
                case 0x64: rep_ = RepNC; clk (2); continue;         // REPNC
                case 0x65: rep_ = RepC;  clk (2); continue;         // REPC
                default: break;
            }
            execute (op);
            break;
        }
    }

    totalCycles_ += std::uint64_t (cycles_);
    return cycles_;
}

std::int64_t V30::run (std::int64_t cycles)
{
    std::int64_t done = 0;
    while (done < cycles)
    {
        if (halted_ && ! nmiPending_ && ! (intr_ && if_))
        {
            totalCycles_ += std::uint64_t (cycles - done);
            return cycles;
        }
        done += step();
    }
    return done;
}

// ---------------------------------------------------------------------------
// String instructions
// ---------------------------------------------------------------------------
void V30::stringOp (std::uint8_t op)
{
    const bool word = op & 1;
    const auto delta = std::uint16_t (df_ ? (word ? -2 : -1) : (word ? 2 : 1));
    const int src = defaultSeg (DS);

    auto once = [&]
    {
        switch (op)
        {
            case 0xA4: wr8 (ES, r_[DI], rd8 (src, r_[SI])); clk (2 * kBusCycle); r_[SI] += delta; r_[DI] += delta; break;
            case 0xA5: wr16 (ES, r_[DI], rd16 (src, r_[SI])); r_[SI] += delta; r_[DI] += delta; break;
            case 0xA6:
            {
                const auto a = rd8 (src, r_[SI]);
                const auto b = rd8 (ES, r_[DI]);
                clk (2 * kBusCycle);
                alu<8> (7, a, b);
                r_[SI] += delta; r_[DI] += delta;
                break;
            }
            case 0xA7:
            {
                const auto a = rd16 (src, r_[SI]);
                const auto b = rd16 (ES, r_[DI]);
                alu<16> (7, a, b);
                r_[SI] += delta; r_[DI] += delta;
                break;
            }
            case 0xAA: wr8 (ES, r_[DI], std::uint8_t (r_[AX])); clk (kBusCycle); r_[DI] += delta; break;
            case 0xAB: wr16 (ES, r_[DI], r_[AX]); r_[DI] += delta; break;
            case 0xAC: setReg8 (0, rd8 (src, r_[SI])); clk (kBusCycle); r_[SI] += delta; break;
            case 0xAD: r_[AX] = rd16 (src, r_[SI]); r_[SI] += delta; break;
            case 0xAE: alu<8> (7, r_[AX] & 0xFF, rd8 (ES, r_[DI])); clk (kBusCycle); r_[DI] += delta; break;
            case 0xAF: alu<16> (7, r_[AX], rd16 (ES, r_[DI])); r_[DI] += delta; break;
            case 0x6C: wr8 (ES, r_[DI], bus_.ioRead8 (r_[DX])); clk (2 * kBusCycle); r_[DI] += delta; break;
            case 0x6D: { const auto v = bus_.ioRead16 (r_[DX]); clk (kBusCycle); wr16 (ES, r_[DI], v); r_[DI] += delta; break; }
            case 0x6E: bus_.ioWrite8 (r_[DX], rd8 (src, r_[SI])); clk (2 * kBusCycle); r_[SI] += delta; break;
            default:   bus_.ioWrite16 (r_[DX], rd16 (src, r_[SI])); clk (kBusCycle); r_[SI] += delta; break;
        }
        clk (3);
    };

    if (rep_ == RepNone)
    {
        once();
        return;
    }

    const bool compares = (op & 0xF6) == 0xA6; // CMPS / SCAS
    clk (2);
    while (r_[CX] != 0)
    {
        once();
        --r_[CX];
        if (compares)
        {
            if (rep_ == RepE  && ! zf_) break;
            if (rep_ == RepNE &&   zf_) break;
            if (rep_ == RepC  && ! cf_) break;
            if (rep_ == RepNC &&   cf_) break;
        }
    }
}

// ---------------------------------------------------------------------------
// One-byte opcodes
// ---------------------------------------------------------------------------
void V30::execute (std::uint8_t op)
{
    // ALU block 00-3F (forms 0..5 of each group of 8)
    if (op < 0x40 && (op & 7) < 6)
    {
        const int aluOp = op >> 3;
        clk (2);
        switch (op & 7)
        {
            case 0: { auto m = decodeModRM(); auto r = alu<8> (aluOp, getRM8 (m), reg8 (m.reg));
                      if (aluOp != 7) setRM8 (m, std::uint8_t (r)); break; }
            case 1: { auto m = decodeModRM(); auto r = alu<16> (aluOp, getRM16 (m), r_[m.reg]);
                      if (aluOp != 7) setRM16 (m, std::uint16_t (r)); break; }
            case 2: { auto m = decodeModRM(); auto r = alu<8> (aluOp, reg8 (m.reg), getRM8 (m));
                      if (aluOp != 7) setReg8 (m.reg, std::uint8_t (r)); break; }
            case 3: { auto m = decodeModRM(); auto r = alu<16> (aluOp, r_[m.reg], getRM16 (m));
                      if (aluOp != 7) r_[m.reg] = std::uint16_t (r); break; }
            case 4: { auto r = alu<8> (aluOp, r_[AX] & 0xFF, fetch8());
                      if (aluOp != 7) setReg8 (0, std::uint8_t (r)); break; }
            default: { auto r = alu<16> (aluOp, r_[AX], fetch16());
                       if (aluOp != 7) r_[AX] = std::uint16_t (r); break; }
        }
        return;
    }

    switch (op)
    {
        // --- segment push/pop, BCD adjust -------------------------------
        case 0x06: case 0x0E: case 0x16: case 0x1E: push (s_[op >> 3]); clk (6); break;
        case 0x07: case 0x17: case 0x1F:
            s_[op >> 3] = pop(); inhibitIrq_ = true; clk (6); break;
        case 0x0F: executeExtended(); break;
        case 0x27: daa(); clk (3); break;
        case 0x2F: das(); clk (3); break;
        case 0x37: aaa(); clk (3); break;
        case 0x3F: aas(); clk (3); break;

        // --- INC/DEC/PUSH/POP r16 ---------------------------------------
        case 0x40: case 0x41: case 0x42: case 0x43: case 0x44: case 0x45: case 0x46: case 0x47:
            r_[op & 7] = std::uint16_t (inc<16> (r_[op & 7])); clk (2); break;
        case 0x48: case 0x49: case 0x4A: case 0x4B: case 0x4C: case 0x4D: case 0x4E: case 0x4F:
            r_[op & 7] = std::uint16_t (dec<16> (r_[op & 7])); clk (2); break;
        case 0x50: case 0x51: case 0x52: case 0x53: case 0x55: case 0x56: case 0x57:
            push (r_[op & 7]); clk (4); break;
        case 0x54: // PUSH SP: the decremented value is pushed (8086 behaviour)
            r_[SP] = std::uint16_t (r_[SP] - 2); wr16 (SS, r_[SP], r_[SP]); clk (4); break;
        case 0x58: case 0x59: case 0x5A: case 0x5B: case 0x5C: case 0x5D: case 0x5E: case 0x5F:
            r_[op & 7] = pop(); clk (4); break;

        // --- 80186 additions --------------------------------------------
        case 0x60: // PUSHA
        {
            const auto sp = r_[SP];
            for (int r = 0; r < 8; ++r) push (r == SP ? sp : r_[r]);
            clk (19);
            break;
        }
        case 0x61: // POPA
            for (int r = 7; r >= 0; --r) { const auto v = pop(); if (r != SP) r_[r] = v; }
            clk (19);
            break;
        case 0x62: // BOUND (CHKIND)
        {
            auto m = decodeModRM();
            const auto lo = std::int16_t (rd16 (m.seg, m.ea));
            const auto hi = std::int16_t (rd16 (m.seg, std::uint16_t (m.ea + 2)));
            const auto v = std::int16_t (r_[m.reg]);
            clk (13);
            if (v < lo || v > hi) interrupt (5); // return address = next instruction
            break;
        }
        case 0x63:                    // undefined: decodes a ModR/M operand, no effect
        case 0x66: case 0x67:         // FPO2 coprocessor escapes: no coprocessor attached
            decodeModRM(); clk (2); break;
        case 0x68: push (fetch16()); clk (5); break;
        case 0x69: case 0x6B: // IMUL r16, rm16, imm
        {
            auto m = decodeModRM();
            const auto a = std::int16_t (getRM16 (m));
            const std::int16_t b = op == 0x69 ? std::int16_t (fetch16()) : std::int16_t (std::int8_t (fetch8()));
            const std::int32_t r = std::int32_t (a) * b;
            r_[m.reg] = std::uint16_t (r);
            cf_ = of_ = r != std::int16_t (r);
            setSZP<16> (std::uint32_t (r));
            clk (30);
            break;
        }
        case 0x6A: push (std::uint16_t (std::int8_t (fetch8()))); clk (5); break;
        case 0x6C: case 0x6D: case 0x6E: case 0x6F: stringOp (op); break;

        // --- conditional jumps --------------------------------------------
        case 0x70: case 0x71: case 0x72: case 0x73: case 0x74: case 0x75: case 0x76: case 0x77:
        case 0x78: case 0x79: case 0x7A: case 0x7B: case 0x7C: case 0x7D: case 0x7E: case 0x7F:
        {
            const auto d = std::int8_t (fetch8());
            if (condition (op & 15)) { ip_ = std::uint16_t (ip_ + d); clk (14); }
            else clk (4);
            break;
        }

        // --- immediate group -----------------------------------------------
        case 0x80: case 0x82:
        {
            auto m = decodeModRM();
            const auto a = getRM8 (m);
            const auto r = alu<8> (m.reg, a, fetch8());
            if (m.reg != 7) setRM8 (m, std::uint8_t (r));
            clk (4);
            break;
        }
        case 0x81: case 0x83:
        {
            auto m = decodeModRM();
            const auto a = getRM16 (m);
            const std::uint16_t b = op == 0x81 ? fetch16() : std::uint16_t (std::int8_t (fetch8()));
            const auto r = alu<16> (m.reg, a, b);
            if (m.reg != 7) setRM16 (m, std::uint16_t (r));
            clk (4);
            break;
        }
        case 0x84: { auto m = decodeModRM(); alu<8> (4, getRM8 (m), reg8 (m.reg)); clk (2); break; }
        case 0x85: { auto m = decodeModRM(); alu<16> (4, getRM16 (m), r_[m.reg]); clk (2); break; }
        case 0x86:
        {
            auto m = decodeModRM();
            const auto a = getRM8 (m);
            setRM8 (m, reg8 (m.reg));
            setReg8 (m.reg, a);
            clk (3);
            break;
        }
        case 0x87:
        {
            auto m = decodeModRM();
            const auto a = getRM16 (m);
            setRM16 (m, r_[m.reg]);
            r_[m.reg] = a;
            clk (3);
            break;
        }
        case 0x88: { auto m = decodeModRM(); setRM8 (m, reg8 (m.reg)); clk (2); break; }
        case 0x89: { auto m = decodeModRM(); setRM16 (m, r_[m.reg]); clk (2); break; }
        case 0x8A: { auto m = decodeModRM(); setReg8 (m.reg, getRM8 (m)); clk (2); break; }
        case 0x8B: { auto m = decodeModRM(); r_[m.reg] = getRM16 (m); clk (2); break; }
        case 0x8C: { auto m = decodeModRM(); setRM16 (m, s_[m.reg & 3]); clk (2); break; }
        case 0x8D: { auto m = decodeModRM(); r_[m.reg] = m.ea; clk (2); break; }
        case 0x8E:
        {
            auto m = decodeModRM();
            s_[m.reg & 3] = getRM16 (m);
            inhibitIrq_ = true;
            clk (2);
            break;
        }
        case 0x8F: { auto m = decodeModRM(); const auto v = pop(); setRM16 (m, v); clk (4); break; }

        // --- XCHG / conversions / flags -------------------------------------
        case 0x90: clk (3); break;
        case 0x91: case 0x92: case 0x93: case 0x94: case 0x95: case 0x96: case 0x97:
        {
            const auto t = r_[AX];
            r_[AX] = r_[op & 7];
            r_[op & 7] = t;
            clk (3);
            break;
        }
        case 0x98: r_[AX] = std::uint16_t (std::int8_t (r_[AX])); clk (2); break;
        case 0x99: r_[DX] = (r_[AX] & 0x8000) ? 0xFFFF : 0; clk (4); break;
        case 0x9A:
        {
            const auto off = fetch16();
            const auto sg = fetch16();
            push (s_[CS]);
            push (ip_);
            s_[CS] = sg;
            ip_ = off;
            clk (15);
            break;
        }
        case 0x9B: clk (2); break; // WAIT (POLL)
        case 0x9C: push (flags()); clk (4); break;
        case 0x9D: setFlags (pop()); clk (4); break;
        case 0x9E: setFlags (std::uint16_t ((flags() & 0xFF00) | (r_[AX] >> 8))); clk (2); break;
        case 0x9F: setReg8 (4, std::uint8_t (flags())); clk (2); break;

        // --- MOV accumulator <-> memory ---------------------------------
        case 0xA0: setReg8 (0, rd8 (defaultSeg (DS), fetch16())); clk (kBusCycle + 2); break;
        case 0xA1: { const auto o = fetch16(); r_[AX] = rd16 (defaultSeg (DS), o); clk (2); break; }
        case 0xA2: wr8 (defaultSeg (DS), fetch16(), std::uint8_t (r_[AX])); clk (kBusCycle + 2); break;
        case 0xA3: { const auto o = fetch16(); wr16 (defaultSeg (DS), o, r_[AX]); clk (2); break; }

        case 0xA4: case 0xA5: case 0xA6: case 0xA7:
        case 0xAA: case 0xAB: case 0xAC: case 0xAD: case 0xAE: case 0xAF:
            stringOp (op);
            break;

        case 0xA8: alu<8> (4, r_[AX] & 0xFF, fetch8()); clk (4); break;
        case 0xA9: alu<16> (4, r_[AX], fetch16()); clk (4); break;

        case 0xB0: case 0xB1: case 0xB2: case 0xB3: case 0xB4: case 0xB5: case 0xB6: case 0xB7:
            setReg8 (op & 7, fetch8()); clk (4); break;
        case 0xB8: case 0xB9: case 0xBA: case 0xBB: case 0xBC: case 0xBD: case 0xBE: case 0xBF:
            r_[op & 7] = fetch16(); clk (4); break;

        // --- shifts by immediate, returns, LES/LDS, MOV imm ----------------
        case 0xC0: { auto m = decodeModRM(); const auto v = getRM8 (m); const auto c = fetch8();
                     setRM8 (m, std::uint8_t (shift<8> (m.reg, v, c))); clk (7); break; }
        case 0xC1: { auto m = decodeModRM(); const auto v = getRM16 (m); const auto c = fetch8();
                     setRM16 (m, std::uint16_t (shift<16> (m.reg, v, c))); clk (7); break; }
        case 0xC2: { const auto n = fetch16(); ip_ = pop(); r_[SP] = std::uint16_t (r_[SP] + n); clk (12); break; }
        case 0xC3: ip_ = pop(); clk (12); break;
        case 0xC4: case 0xC5:
        {
            auto m = decodeModRM();
            r_[m.reg] = rd16 (m.seg, m.ea);
            s_[op == 0xC4 ? ES : DS] = rd16 (m.seg, std::uint16_t (m.ea + 2));
            clk (2);
            break;
        }
        case 0xC6: { auto m = decodeModRM(); setRM8 (m, fetch8()); clk (3); break; }
        case 0xC7: { auto m = decodeModRM(); setRM16 (m, fetch16()); clk (3); break; }
        case 0xC8: // ENTER (PREPARE)
        {
            const auto size = fetch16();
            const auto level = fetch8();
            push (r_[BP]);
            const auto frame = r_[SP];
            if (level > 0)
            {
                for (int i = 1; i < level; ++i)
                {
                    r_[BP] = std::uint16_t (r_[BP] - 2);
                    push (rd16 (SS, r_[BP]));
                }
                push (frame);
            }
            r_[BP] = frame;
            r_[SP] = std::uint16_t (r_[SP] - size);
            clk (16 + 8 * level);
            break;
        }
        case 0xC9: r_[SP] = r_[BP]; r_[BP] = pop(); clk (6); break; // LEAVE (DISPOSE)
        case 0xCA: { const auto n = fetch16(); ip_ = pop(); s_[CS] = pop(); r_[SP] = std::uint16_t (r_[SP] + n); clk (21); break; }
        case 0xCB: ip_ = pop(); s_[CS] = pop(); clk (21); break;
        case 0xCC: interrupt (3); break;
        case 0xCD: interrupt (fetch8()); break;
        case 0xCE: if (of_) interrupt (4); else clk (4); break;
        case 0xCF: ip_ = pop(); s_[CS] = pop(); setFlags (pop()); clk (27); break;

        // --- shifts by 1 / CL, BCD, XLAT --------------------------------
        case 0xD0: { auto m = decodeModRM(); setRM8 (m, std::uint8_t (shift<8> (m.reg, getRM8 (m), 1))); clk (2); break; }
        case 0xD1: { auto m = decodeModRM(); setRM16 (m, std::uint16_t (shift<16> (m.reg, getRM16 (m), 1))); clk (2); break; }
        case 0xD2: { auto m = decodeModRM(); setRM8 (m, std::uint8_t (shift<8> (m.reg, getRM8 (m), r_[CX] & 0xFF))); clk (7); break; }
        case 0xD3: { auto m = decodeModRM(); setRM16 (m, std::uint16_t (shift<16> (m.reg, getRM16 (m), r_[CX] & 0xFF))); clk (7); break; }
        case 0xD4: // AAM (CVTBD)
        {
            const auto base = fetch8();
            const std::uint8_t al = std::uint8_t (r_[AX]);
            clk (15);
            // Base 0 raises no exception on the V30: AH = FF, AL unchanged.
            r_[AX] = base == 0 ? std::uint16_t (0xFF00 | al)
                               : std::uint16_t (((al / base) << 8) | (al % base));
            setSZP<8> (r_[AX] & 0xFF);
            break;
        }
        case 0xD5: // AAD (CVTDB): the V30 ignores the operand and always uses base 10
        {
            fetch8();
            const std::uint8_t al = std::uint8_t ((r_[AX] >> 8) * 10 + (r_[AX] & 0xFF));
            r_[AX] = al;
            setSZP<8> (al);
            clk (7);
            break;
        }
        case 0xD6: // undocumented alias of XLAT (TRANS)
        case 0xD7: setReg8 (0, rd8 (defaultSeg (DS), std::uint16_t (r_[BX] + (r_[AX] & 0xFF)))); clk (5); break;
        case 0xD8: case 0xD9: case 0xDA: case 0xDB: case 0xDC: case 0xDD: case 0xDE: case 0xDF:
            decodeModRM(); clk (2); break; // FPU escape: no coprocessor attached

        // --- loops, I/O, calls and jumps -------------------------------------
        case 0xE0: case 0xE1: case 0xE2:
        {
            const auto d = std::int8_t (fetch8());
            --r_[CX];
            bool take = r_[CX] != 0;
            if (op == 0xE0) take = take && ! zf_;
            if (op == 0xE1) take = take && zf_;
            if (take) { ip_ = std::uint16_t (ip_ + d); clk (14); }
            else clk (5);
            break;
        }
        case 0xE3:
        {
            const auto d = std::int8_t (fetch8());
            if (r_[CX] == 0) { ip_ = std::uint16_t (ip_ + d); clk (13); }
            else clk (5);
            break;
        }
        case 0xE4: setReg8 (0, bus_.ioRead8 (fetch8())); clk (9); break;
        case 0xE5: r_[AX] = bus_.ioRead16 (fetch8()); clk (9); break;
        case 0xE6: bus_.ioWrite8 (fetch8(), std::uint8_t (r_[AX])); clk (8); break;
        case 0xE7: bus_.ioWrite16 (fetch8(), r_[AX]); clk (8); break;
        case 0xE8: { const auto d = fetch16(); push (ip_); ip_ = std::uint16_t (ip_ + d); clk (16); break; }
        case 0xE9: { const auto d = fetch16(); ip_ = std::uint16_t (ip_ + d); clk (13); break; }
        case 0xEA: { const auto off = fetch16(); const auto sg = fetch16(); ip_ = off; s_[CS] = sg; clk (15); break; }
        case 0xEB: { const auto d = std::int8_t (fetch8()); ip_ = std::uint16_t (ip_ + d); clk (12); break; }
        case 0xEC: setReg8 (0, bus_.ioRead8 (r_[DX])); clk (8); break;
        case 0xED: r_[AX] = bus_.ioRead16 (r_[DX]); clk (8); break;
        case 0xEE: bus_.ioWrite8 (r_[DX], std::uint8_t (r_[AX])); clk (8); break;
        case 0xEF: bus_.ioWrite16 (r_[DX], r_[AX]); clk (8); break;

        // --- misc --------------------------------------------------------
        case 0xF4: halted_ = true; clk (2); break;       // HLT
        case 0xF5: cf_ = ! cf_; clk (2); break;
        case 0xF6:
        {
            auto m = decodeModRM();
            const auto v = getRM8 (m);
            switch (m.reg)
            {
                case 0: case 1: alu<8> (4, v, fetch8()); clk (4); break;
                case 2: setRM8 (m, std::uint8_t (~v)); clk (2); break;
                case 3: { const auto r = alu<8> (5, 0, v); setRM8 (m, std::uint8_t (r)); clk (2); break; }
                default: mul<8> (m.reg, v); break;
            }
            break;
        }
        case 0xF7:
        {
            auto m = decodeModRM();
            const auto v = getRM16 (m);
            switch (m.reg)
            {
                case 0: case 1: alu<16> (4, v, fetch16()); clk (4); break;
                case 2: setRM16 (m, std::uint16_t (~v)); clk (2); break;
                case 3: { const auto r = alu<16> (5, 0, v); setRM16 (m, std::uint16_t (r)); clk (2); break; }
                default: mul<16> (m.reg, v); break;
            }
            break;
        }
        case 0xF8: cf_ = false; clk (2); break;
        case 0xF9: cf_ = true;  clk (2); break;
        case 0xFA: if_ = false; clk (2); break;
        case 0xFB: if_ = true; inhibitIrq_ = true; clk (2); break;
        case 0xFC: df_ = false; clk (2); break;
        case 0xFD: df_ = true;  clk (2); break;
        case 0xFE:
        {
            auto m = decodeModRM();
            const auto v = getRM8 (m);
            if (m.reg == 0)      setRM8 (m, std::uint8_t (inc<8> (v)));
            else if (m.reg == 1) setRM8 (m, std::uint8_t (dec<8> (v)));
            clk (2);
            break;
        }
        case 0xFF:
        {
            auto m = decodeModRM();
            switch (m.reg)
            {
                case 0: setRM16 (m, std::uint16_t (inc<16> (getRM16 (m)))); clk (2); break;
                case 1: setRM16 (m, std::uint16_t (dec<16> (getRM16 (m)))); clk (2); break;
                case 2: { const auto t = getRM16 (m); push (ip_); ip_ = t; clk (16); break; }
                case 3:
                {
                    const auto off = rd16 (m.seg, m.ea);
                    const auto sg = rd16 (m.seg, std::uint16_t (m.ea + 2));
                    push (s_[CS]);
                    push (ip_);
                    s_[CS] = sg;
                    ip_ = off;
                    clk (15);
                    break;
                }
                case 4: ip_ = getRM16 (m); clk (11); break;
                case 5:
                    ip_ = rd16 (m.seg, m.ea);
                    s_[CS] = rd16 (m.seg, std::uint16_t (m.ea + 2));
                    clk (15);
                    break;
                default: // PUSH rm16 (7 is an alias)
                    if (m.isReg() && m.rm == SP)
                    {
                        r_[SP] = std::uint16_t (r_[SP] - 2);
                        wr16 (SS, r_[SP], r_[SP]);
                    }
                    else push (getRM16 (m));
                    clk (5);
                    break;
            }
            break;
        }

        default:
            clk (2); // remaining undefined opcodes behave as NOP
            break;
    }
}

// ---------------------------------------------------------------------------
// NEC extended opcodes (0F xx)
// ---------------------------------------------------------------------------
void V30::executeExtended()
{
    const auto op = fetch8();

    switch (op)
    {
        // TEST1 / CLR1 / SET1 / NOT1, bit number in CL (10-17) or immediate (18-1F)
        case 0x10: case 0x11: case 0x12: case 0x13: case 0x14: case 0x15: case 0x16: case 0x17:
        case 0x18: case 0x19: case 0x1A: case 0x1B: case 0x1C: case 0x1D: case 0x1E: case 0x1F:
        {
            auto m = decodeModRM();
            const bool word = op & 1;
            const std::uint32_t v = word ? getRM16 (m) : getRM8 (m);
            const unsigned n = ((op & 8) ? fetch8() : (r_[CX] & 0xFF)) & (word ? 15u : 7u);
            const std::uint32_t bit = 1u << n;
            std::uint32_t r = v;

            switch ((op >> 1) & 3)
            {
                case 0: // TEST1: flags as for AND with the bit mask
                    if (word) alu<16> (4, v, bit); else alu<8> (4, v, bit);
                    clk (3);
                    return;
                case 1: r = v & ~bit; break;                                    // CLR1
                case 2: r = v | bit; break;                                     // SET1
                default: r = v ^ bit; break;                                    // NOT1
            }
            if (word) setRM16 (m, std::uint16_t (r));
            else      setRM8 (m, std::uint8_t (r));
            clk (4);
            return;
        }

        case 0x20: case 0x22: case 0x26: // ADD4S / SUB4S / CMP4S
        {
            const unsigned bytes = ((r_[CX] & 0xFF) + 1) / 2;
            const int src = defaultSeg (DS);
            const auto savedAx = r_[AX];
            bool carry = false;
            bool zero = true;

            for (unsigned i = 0; i < bytes; ++i)
            {
                const auto so = std::uint16_t (r_[SI] + i);
                const auto dof = std::uint16_t (r_[DI] + i);
                const auto s = rd8 (src, so);
                const auto d = rd8 (ES, dof);

                cf_ = carry;
                if (op == 0x20)
                {
                    const auto r = alu<8> (2, d, s);  // ADC
                    r_[AX] = std::uint16_t ((r_[AX] & 0xFF00) | r);
                    daa();
                }
                else
                {
                    const auto r = alu<8> (3, d, s);  // SBB
                    r_[AX] = std::uint16_t ((r_[AX] & 0xFF00) | r);
                    das();
                }
                carry = cf_;
                const auto res = std::uint8_t (r_[AX]);
                if (res != 0) zero = false;
                if (op != 0x26) wr8 (ES, dof, res);
                clk (19);
            }

            r_[AX] = savedAx;
            cf_ = carry;
            zf_ = zero;
            return;
        }

        case 0x28: // ROL4
        {
            auto m = decodeModRM();
            const auto v = getRM8 (m);
            const auto al = std::uint8_t (r_[AX]);
            setRM8 (m, std::uint8_t ((v << 4) | (al & 0x0F)));
            setReg8 (0, std::uint8_t (((al & 0x0F) << 4) | (v >> 4)));
            clk (13);
            return;
        }
        case 0x2A: // ROR4
        {
            auto m = decodeModRM();
            const auto v = getRM8 (m);
            const auto al = std::uint8_t (r_[AX]);
            setRM8 (m, std::uint8_t (((al & 0x0F) << 4) | (v >> 4)));
            setReg8 (0, v);
            clk (17);
            return;
        }

        case 0x31: case 0x39: // INS: insert a bit field from AW into DS1:IY
        case 0x33: case 0x3B: // EXT: extract a bit field from DS0:IX into AW
        {
            auto m = decodeModRM();
            const int offsetReg = m.rm;
            const unsigned offset = reg8 (offsetReg) & 15u;
            const unsigned length = ((op & 8) ? fetch8() : reg8 (m.reg)) & 15u;
            const unsigned bits = length + 1;
            const std::uint32_t mask = (1u << bits) - 1;
            const bool insert = (op & 2) == 0;

            // The offset register is written back before AW is read (matters when it is AL or AH).
            setReg8 (offsetReg, std::uint8_t ((offset + bits) & 15));

            if (insert)
            {
                std::uint32_t w = rd16 (ES, r_[DI]);
                if (offset + bits > 16) w |= std::uint32_t (rd16 (ES, std::uint16_t (r_[DI] + 2))) << 16;
                w = (w & ~(mask << offset)) | ((r_[AX] & mask) << offset);
                wr16 (ES, r_[DI], std::uint16_t (w));
                if (offset + bits > 16) wr16 (ES, std::uint16_t (r_[DI] + 2), std::uint16_t (w >> 16));
            }
            else
            {
                const int src = defaultSeg (DS);
                std::uint32_t w = rd16 (src, r_[SI]);
                if (offset + bits > 16) w |= std::uint32_t (rd16 (src, std::uint16_t (r_[SI] + 2))) << 16;
                r_[AX] = std::uint16_t ((w >> offset) & mask);
            }

            if (offset + bits > 15)
            {
                auto& ptr = insert ? r_[DI] : r_[SI];
                ptr = std::uint16_t (ptr + 2);
            }
            clk (insert ? 39 : 34);
            return;
        }

        case 0xFF: // BRKEM: 8080 emulation mode is not supported, behave like BRK
            interrupt (fetch8());
            return;

        default:
            clk (2);
            return;
    }
}

} // namespace za0::cpu
