// SPDX-License-Identifier: MIT
#include "rom/Sha1.h"

#include <cstring>

namespace za0 {

namespace {
constexpr std::uint32_t rol (std::uint32_t v, int n) { return (v << n) | (v >> (32 - n)); }
}

Sha1::Sha1()
    : h_ { 0x67452301u, 0xEFCDAB89u, 0x98BADCFEu, 0x10325476u, 0xC3D2E1F0u }
{
}

void Sha1::processBlock (const std::uint8_t* block)
{
    std::uint32_t w[80];
    for (int i = 0; i < 16; ++i)
        w[i] = (std::uint32_t (block[i * 4]) << 24) | (std::uint32_t (block[i * 4 + 1]) << 16)
             | (std::uint32_t (block[i * 4 + 2]) << 8) | std::uint32_t (block[i * 4 + 3]);
    for (int i = 16; i < 80; ++i)
        w[i] = rol (w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);

    std::uint32_t a = h_[0], b = h_[1], c = h_[2], d = h_[3], e = h_[4];

    for (int i = 0; i < 80; ++i)
    {
        std::uint32_t f, k;
        if (i < 20)      { f = (b & c) | (~b & d);           k = 0x5A827999u; }
        else if (i < 40) { f = b ^ c ^ d;                    k = 0x6ED9EBA1u; }
        else if (i < 60) { f = (b & c) | (b & d) | (c & d);  k = 0x8F1BBCDCu; }
        else             { f = b ^ c ^ d;                    k = 0xCA62C1D6u; }

        const std::uint32_t t = rol (a, 5) + f + e + k + w[i];
        e = d; d = c; c = rol (b, 30); b = a; a = t;
    }

    h_[0] += a; h_[1] += b; h_[2] += c; h_[3] += d; h_[4] += e;
}

void Sha1::update (const void* data, std::size_t size)
{
    const auto* p = static_cast<const std::uint8_t*> (data);
    totalBytes_ += size;

    while (size > 0)
    {
        const std::size_t n = std::min<std::size_t> (64 - bufferLen_, size);
        std::memcpy (buffer_.data() + bufferLen_, p, n);
        bufferLen_ += n; p += n; size -= n;

        if (bufferLen_ == 64)
        {
            processBlock (buffer_.data());
            bufferLen_ = 0;
        }
    }
}

Sha1::Digest Sha1::finish()
{
    const std::uint64_t bitLen = totalBytes_ * 8;
    const std::uint8_t pad80 = 0x80, zero = 0;

    update (&pad80, 1);
    while (bufferLen_ != 56)
        update (&zero, 1);

    std::uint8_t len[8];
    for (int i = 0; i < 8; ++i)
        len[i] = std::uint8_t (bitLen >> (56 - 8 * i));
    update (len, 8);

    Digest out {};
    for (int i = 0; i < 5; ++i)
        for (int j = 0; j < 4; ++j)
            out[std::size_t (i * 4 + j)] = std::uint8_t (h_[std::size_t (i)] >> (24 - 8 * j));
    return out;
}

Sha1::Digest Sha1::of (const void* data, std::size_t size)
{
    Sha1 s;
    s.update (data, size);
    return s.finish();
}

std::string Sha1::toHex (const Digest& d)
{
    static const char* hex = "0123456789abcdef";
    std::string s;
    s.reserve (40);
    for (auto b : d) { s += hex[b >> 4]; s += hex[b & 15]; }
    return s;
}

} // namespace za0
