// SPDX-License-Identifier: MIT
#include "cpu/V30Disasm.h"

#include <cstdio>

namespace za0::cpu {

namespace {

const char* const kR8[]  = { "al", "cl", "dl", "bl", "ah", "ch", "dh", "bh" };
const char* const kR16[] = { "ax", "cx", "dx", "bx", "sp", "bp", "si", "di" };
const char* const kSeg[] = { "es", "cs", "ss", "ds" };
const char* const kAlu[] = { "add", "or", "adc", "sbb", "and", "sub", "xor", "cmp" };
const char* const kShf[] = { "rol", "ror", "rcl", "rcr", "shl", "shr", "shl", "sar" };
const char* const kJcc[] = { "jo", "jno", "jb", "jnb", "jz", "jnz", "jbe", "ja",
                             "js", "jns", "jp", "jnp", "jl", "jge", "jle", "jg" };
const char* const kEa[]  = { "bx+si", "bx+di", "bp+si", "bp+di", "si", "di", "bp", "bx" };

std::string hex (unsigned v, int digits)
{
    char b[16];
    std::snprintf (b, sizeof b, "%0*X", digits, v);
    return b;
}

struct Decoder
{
    const std::function<std::uint8_t (std::uint32_t)>& read;
    std::uint16_t cs, ip0, ip;
    std::string segPrefix;
    int segIndex = -1;
    DisasmLine out;

    std::uint8_t u8() { return read (((std::uint32_t (cs) << 4) + ip++) & 0xFFFFF); }
    std::uint16_t u16() { const auto lo = u8(); return std::uint16_t (lo | (u8() << 8)); }

    struct M { int mod, reg, rm; std::string mem; };

    M modrm()
    {
        const auto b = u8();
        M m { b >> 6, (b >> 3) & 7, b & 7, {} };
        if (m.mod == 3) return m;

        std::string e;
        out.memSeg = segIndex >= 0 ? segIndex : ((m.rm == 2 || m.rm == 3 || (m.rm == 6 && m.mod != 0)) ? 2 : 3);
        if (m.mod == 0 && m.rm == 6)
        {
            const auto o = u16();
            out.hasAbsMem = true;
            out.absOff = o;
            e = hex (o, 4) + "h";
        }
        else
        {
            e = kEa[m.rm];
            if (m.mod == 1)
            {
                const auto d = std::int8_t (u8());
                e += (d < 0 ? "-" : "+") + hex (unsigned (d < 0 ? -d : d), 2) + "h";
            }
            else if (m.mod == 2) e += "+" + hex (u16(), 4) + "h";
        }
        m.mem = "[" + (segPrefix.empty() ? std::string() : segPrefix + ":") + e + "]";
        return m;
    }

    std::string rm8 (const M& m)  { return m.mod == 3 ? kR8[m.rm]  : "byte " + m.mem; }
    std::string rm16 (const M& m) { return m.mod == 3 ? kR16[m.rm] : "word " + m.mem; }
    std::string memOff (std::uint16_t o)
    {
        out.hasAbsMem = true;
        out.absOff = o;
        out.memSeg = segIndex >= 0 ? segIndex : 3;
        return "[" + (segPrefix.empty() ? std::string() : segPrefix + ":") + hex (o, 4) + "h]";
    }

    std::string nearTarget (int disp, bool call)
    {
        const auto t = std::uint16_t (ip + disp);
        out.isBranch = out.hasTarget = true;
        out.isCall = call;
        out.targetSeg = cs;
        out.targetOff = t;
        return hex (t, 4) + "h";
    }

    std::string decode();
    std::string extended();
};

std::string Decoder::extended()
{
    const auto op = u8();
    if (op >= 0x10 && op <= 0x1F)
    {
        static const char* const n[] = { "test1", "clr1", "set1", "not1" };
        auto m = modrm();
        const bool w = op & 1;
        const std::string dst = w ? rm16 (m) : rm8 (m);
        const std::string src = (op & 8) ? hex (u8(), 2) + "h" : "cl";
        return std::string (n[(op >> 1) & 3]) + " " + dst + ", " + src;
    }
    switch (op)
    {
        case 0x20: return "add4s";
        case 0x22: return "sub4s";
        case 0x26: return "cmp4s";
        case 0x28: { auto m = modrm(); return "rol4 " + rm8 (m); }
        case 0x2A: { auto m = modrm(); return "ror4 " + rm8 (m); }
        case 0x31: { auto m = modrm(); return std::string ("ins ") + kR8[m.rm] + ", " + kR8[m.reg]; }
        case 0x33: { auto m = modrm(); return std::string ("ext ") + kR8[m.rm] + ", " + kR8[m.reg]; }
        case 0x39: { auto m = modrm(); return std::string ("ins ") + kR8[m.rm] + ", " + hex (u8(), 2) + "h"; }
        case 0x3B: { auto m = modrm(); return std::string ("ext ") + kR8[m.rm] + ", " + hex (u8(), 2) + "h"; }
        case 0xFF: out.isBranch = true; return "brkem " + hex (u8(), 2) + "h";
        default: return "db 0Fh, " + hex (op, 2) + "h";
    }
}

std::string Decoder::decode()
{
    std::string rep;

    for (;;)
    {
        const auto op = u8();

        switch (op)
        {
            case 0x26: case 0x2E: case 0x36: case 0x3E: segIndex = (op >> 3) & 3; segPrefix = kSeg[segIndex]; continue;
            case 0xF0: rep += "lock "; continue;
            case 0xF2: rep += "repne "; continue;
            case 0xF3: rep += "rep "; continue;
            case 0x64: rep += "repnc "; continue;
            case 0x65: rep += "repc "; continue;
            default: break;
        }

        auto R = [&] (std::string s) { return rep + s; };

        if (op < 0x40 && (op & 7) < 6)
        {
            const std::string n = kAlu[op >> 3];
            switch (op & 7)
            {
                case 0: { auto m = modrm(); return n + " " + rm8 (m) + ", " + kR8[m.reg]; }
                case 1: { auto m = modrm(); return n + " " + rm16 (m) + ", " + kR16[m.reg]; }
                case 2: { auto m = modrm(); return n + " " + kR8[m.reg] + ", " + rm8 (m); }
                case 3: { auto m = modrm(); return n + " " + kR16[m.reg] + ", " + rm16 (m); }
                case 4: return n + " al, " + hex (u8(), 2) + "h";
                default: return n + " ax, " + hex (u16(), 4) + "h";
            }
        }

        if (op >= 0x40 && op <= 0x5F)
        {
            static const char* const n[] = { "inc", "dec", "push", "pop" };
            return std::string (n[(op - 0x40) >> 3]) + " " + kR16[op & 7];
        }
        if (op >= 0x70 && op <= 0x7F) { const auto d = std::int8_t (u8()); return std::string (kJcc[op & 15]) + " " + nearTarget (d, false); }
        if (op >= 0x91 && op <= 0x97) return std::string ("xchg ax, ") + kR16[op & 7];
        if (op >= 0xB0 && op <= 0xB7) return std::string ("mov ") + kR8[op & 7] + ", " + hex (u8(), 2) + "h";
        if (op >= 0xB8 && op <= 0xBF)
        {
            const auto v = u16();
            if ((op & 7) == 2) { out.loadsDxImm = true; out.imm = v; }
            return std::string ("mov ") + kR16[op & 7] + ", " + hex (v, 4) + "h";
        }
        if (op >= 0xD8 && op <= 0xDF) { auto m = modrm(); return "esc " + hex (op & 7, 1) + ", " + rm16 (m); }

        switch (op)
        {
            case 0x06: case 0x0E: case 0x16: case 0x1E: return std::string ("push ") + kSeg[op >> 3];
            case 0x07: case 0x17: case 0x1F: return std::string ("pop ") + kSeg[op >> 3];
            case 0x0F: return extended();
            case 0x27: return "daa";
            case 0x2F: return "das";
            case 0x37: return "aaa";
            case 0x3F: return "aas";
            case 0x60: return "pusha";
            case 0x61: return "popa";
            case 0x62: { auto m = modrm(); return std::string ("bound ") + kR16[m.reg] + ", " + m.mem; }
            case 0x68: return "push " + hex (u16(), 4) + "h";
            case 0x69: { auto m = modrm(); return std::string ("imul ") + kR16[m.reg] + ", " + rm16 (m) + ", " + hex (u16(), 4) + "h"; }
            case 0x6A: return "push " + hex (u8(), 2) + "h";
            case 0x6B: { auto m = modrm(); return std::string ("imul ") + kR16[m.reg] + ", " + rm16 (m) + ", " + hex (u8(), 2) + "h"; }
            case 0x6C: out.ioUsesDx = true; return R ("insb");
            case 0x6D: out.ioUsesDx = true; return R ("insw");
            case 0x6E: out.ioUsesDx = out.ioWrite = true; return R ("outsb");
            case 0x6F: out.ioUsesDx = out.ioWrite = true; return R ("outsw");
            case 0x80: case 0x82: { auto m = modrm(); return std::string (kAlu[m.reg]) + " " + rm8 (m) + ", " + hex (u8(), 2) + "h"; }
            case 0x81: { auto m = modrm(); return std::string (kAlu[m.reg]) + " " + rm16 (m) + ", " + hex (u16(), 4) + "h"; }
            case 0x83: { auto m = modrm(); const auto v = std::int8_t (u8());
                         return std::string (kAlu[m.reg]) + " " + rm16 (m) + ", " + (v < 0 ? "-" : "") + hex (unsigned (v < 0 ? -v : v), 2) + "h"; }
            case 0x84: { auto m = modrm(); return "test " + rm8 (m) + ", " + kR8[m.reg]; }
            case 0x85: { auto m = modrm(); return "test " + rm16 (m) + ", " + kR16[m.reg]; }
            case 0x86: { auto m = modrm(); return "xchg " + rm8 (m) + ", " + kR8[m.reg]; }
            case 0x87: { auto m = modrm(); return "xchg " + rm16 (m) + ", " + kR16[m.reg]; }
            case 0x88: { auto m = modrm(); return "mov " + rm8 (m) + ", " + kR8[m.reg]; }
            case 0x89: { auto m = modrm(); return "mov " + rm16 (m) + ", " + kR16[m.reg]; }
            case 0x8A: { auto m = modrm(); return std::string ("mov ") + kR8[m.reg] + ", " + rm8 (m); }
            case 0x8B: { auto m = modrm(); return std::string ("mov ") + kR16[m.reg] + ", " + rm16 (m); }
            case 0x8C: { auto m = modrm(); return "mov " + rm16 (m) + ", " + kSeg[m.reg & 3]; }
            case 0x8D: { auto m = modrm(); return std::string ("lea ") + kR16[m.reg] + ", " + m.mem; }
            case 0x8E: { auto m = modrm(); return std::string ("mov ") + kSeg[m.reg & 3] + ", " + rm16 (m); }
            case 0x8F: { auto m = modrm(); return "pop " + rm16 (m); }
            case 0x90: return "nop";
            case 0x98: return "cbw";
            case 0x99: return "cwd";
            case 0x9A:
            {
                const auto o = u16(), s = u16();
                out.isBranch = out.hasTarget = out.isCall = out.isFar = true;
                out.targetSeg = s; out.targetOff = o;
                return "call " + hex (s, 4) + ":" + hex (o, 4);
            }
            case 0x9B: return "wait";
            case 0x9C: return "pushf";
            case 0x9D: return "popf";
            case 0x9E: return "sahf";
            case 0x9F: return "lahf";
            case 0xA0: return "mov al, " + memOff (u16());
            case 0xA1: return "mov ax, " + memOff (u16());
            case 0xA2: return "mov " + memOff (u16()) + ", al";
            case 0xA3: return "mov " + memOff (u16()) + ", ax";
            case 0xA4: return R ("movsb");
            case 0xA5: return R ("movsw");
            case 0xA6: return R ("cmpsb");
            case 0xA7: return R ("cmpsw");
            case 0xA8: return "test al, " + hex (u8(), 2) + "h";
            case 0xA9: return "test ax, " + hex (u16(), 4) + "h";
            case 0xAA: return R ("stosb");
            case 0xAB: return R ("stosw");
            case 0xAC: return R ("lodsb");
            case 0xAD: return R ("lodsw");
            case 0xAE: return R ("scasb");
            case 0xAF: return R ("scasw");
            case 0xC0: { auto m = modrm(); return std::string (kShf[m.reg]) + " " + rm8 (m) + ", " + hex (u8(), 2) + "h"; }
            case 0xC1: { auto m = modrm(); return std::string (kShf[m.reg]) + " " + rm16 (m) + ", " + hex (u8(), 2) + "h"; }
            case 0xC2: out.isBranch = out.isReturn = true; return "ret " + hex (u16(), 4) + "h";
            case 0xC3: out.isBranch = out.isReturn = true; return "ret";
            case 0xC4: { auto m = modrm(); return std::string ("les ") + kR16[m.reg] + ", " + m.mem; }
            case 0xC5: { auto m = modrm(); return std::string ("lds ") + kR16[m.reg] + ", " + m.mem; }
            case 0xC6: { auto m = modrm(); return "mov " + rm8 (m) + ", " + hex (u8(), 2) + "h"; }
            case 0xC7: { auto m = modrm(); return "mov " + rm16 (m) + ", " + hex (u16(), 4) + "h"; }
            case 0xC8: { const auto s = u16(); return "enter " + hex (s, 4) + "h, " + hex (u8(), 2) + "h"; }
            case 0xC9: return "leave";
            case 0xCA: out.isBranch = out.isReturn = true; return "retf " + hex (u16(), 4) + "h";
            case 0xCB: out.isBranch = out.isReturn = true; return "retf";
            case 0xCC: out.isBranch = true; return "int 3";
            case 0xCD: out.isBranch = true; return "int " + hex (u8(), 2) + "h";
            case 0xCE: return "into";
            case 0xCF: out.isBranch = out.isReturn = true; return "iret";
            case 0xD0: { auto m = modrm(); return std::string (kShf[m.reg]) + " " + rm8 (m) + ", 1"; }
            case 0xD1: { auto m = modrm(); return std::string (kShf[m.reg]) + " " + rm16 (m) + ", 1"; }
            case 0xD2: { auto m = modrm(); return std::string (kShf[m.reg]) + " " + rm8 (m) + ", cl"; }
            case 0xD3: { auto m = modrm(); return std::string (kShf[m.reg]) + " " + rm16 (m) + ", cl"; }
            case 0xD4: return "aam " + hex (u8(), 2) + "h";
            case 0xD5: return "aad " + hex (u8(), 2) + "h";
            case 0xD6: case 0xD7: return "xlat";
            case 0xE0: { const auto d = std::int8_t (u8()); return "loopnz " + nearTarget (d, false); }
            case 0xE1: { const auto d = std::int8_t (u8()); return "loopz " + nearTarget (d, false); }
            case 0xE2: { const auto d = std::int8_t (u8()); return "loop " + nearTarget (d, false); }
            case 0xE3: { const auto d = std::int8_t (u8()); return "jcxz " + nearTarget (d, false); }
            case 0xE4: case 0xE5: case 0xE6: case 0xE7:
            {
                const auto p = u8();
                out.ioPort = p;
                out.ioWrite = op >= 0xE6;
                const std::string r = (op & 1) ? "ax" : "al";
                return out.ioWrite ? "out " + hex (p, 2) + "h, " + r : "in " + r + ", " + hex (p, 2) + "h";
            }
            case 0xE8: { const auto d = std::int16_t (u16()); return "call " + nearTarget (d, true); }
            case 0xE9: { const auto d = std::int16_t (u16()); out.isUncondJump = true; return "jmp " + nearTarget (d, false); }
            case 0xEA:
            {
                const auto o = u16(), s = u16();
                out.isBranch = out.hasTarget = out.isFar = out.isUncondJump = true;
                out.targetSeg = s; out.targetOff = o;
                return "jmp " + hex (s, 4) + ":" + hex (o, 4);
            }
            case 0xEB: { const auto d = std::int8_t (u8()); out.isUncondJump = true; return "jmp " + nearTarget (d, false); }
            case 0xEC: out.ioUsesDx = true; return "in al, dx";
            case 0xED: out.ioUsesDx = true; return "in ax, dx";
            case 0xEE: out.ioUsesDx = out.ioWrite = true; return "out dx, al";
            case 0xEF: out.ioUsesDx = out.ioWrite = true; return "out dx, ax";
            case 0xF4: return "hlt";
            case 0xF5: return "cmc";
            case 0xF6: case 0xF7:
            {
                static const char* const n[] = { "test", "test", "not", "neg", "mul", "imul", "div", "idiv" };
                auto m = modrm();
                const bool w = op & 1;
                std::string s = std::string (n[m.reg]) + " " + (w ? rm16 (m) : rm8 (m));
                if (m.reg < 2) s += ", " + (w ? hex (u16(), 4) : hex (u8(), 2)) + "h";
                return s;
            }
            case 0xF8: return "clc";
            case 0xF9: return "stc";
            case 0xFA: return "cli";
            case 0xFB: return "sti";
            case 0xFC: return "cld";
            case 0xFD: return "std";
            case 0xFE: { auto m = modrm(); return std::string (m.reg == 0 ? "inc " : m.reg == 1 ? "dec " : "?? ") + rm8 (m); }
            case 0xFF:
            {
                static const char* const n[] = { "inc", "dec", "call", "call far", "jmp", "jmp far", "push", "push" };
                auto m = modrm();
                if (m.reg >= 2 && m.reg <= 5)
                {
                    out.isBranch = out.isIndirect = true;
                    out.isCall = m.reg <= 3;
                    out.isUncondJump = m.reg >= 4;
                }
                return std::string (n[m.reg]) + " " + rm16 (m);
            }
            default: return "db " + hex (op, 2) + "h";
        }
    }
}

} // namespace

DisasmLine disassemble (const std::function<std::uint8_t (std::uint32_t)>& read, std::uint16_t cs, std::uint16_t ip)
{
    Decoder d { read, cs, ip, ip, {}, -1, {} };
    d.out.text = d.decode();
    d.out.length = std::uint16_t (d.ip - d.ip0);
    return d.out;
}

} // namespace za0::cpu
