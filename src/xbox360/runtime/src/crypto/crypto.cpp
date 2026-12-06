// Hashes, ciphers and RSA in plain C++: see crypto.h.

#include "crypto/crypto.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>

namespace crypto
{
    namespace
    {
        uint32_t Rol(uint32_t v, int n) { return std::rotl(v, n); }

        // The Merkle-Damgard framing both hashes share: 64-byte blocks, 0x80 then zeros, the bit length in the last 8 bytes
        // (big-endian for SHA-1, little-endian for MD5).
        template <typename State, typename BlockFn>
        void Absorb(State& h, uint8_t buffer[64], uint64_t& length, const void* data, size_t size, BlockFn block)
        {
            auto* p = static_cast<const uint8_t*>(data);
            size_t used = size_t(length % 64);
            length += size;
            while (size)
            {
                const size_t take = std::min(size, 64 - used);
                std::memcpy(buffer + used, p, take);
                used += take;
                p += take;
                size -= take;
                if (used == 64)
                {
                    block(h, buffer);
                    used = 0;
                }
            }
        }

        template <typename State, typename BlockFn>
        void Pad(State& h, uint8_t buffer[64], uint64_t length, bool bigEndian, BlockFn block)
        {
            size_t used = size_t(length % 64);
            const uint64_t bits = length * 8;
            buffer[used++] = 0x80;
            if (used > 56)
            {
                std::memset(buffer + used, 0, 64 - used);
                block(h, buffer);
                used = 0;
            }
            std::memset(buffer + used, 0, 56 - used);
            for (int i = 0; i < 8; i++)
                buffer[56 + i] = uint8_t(bits >> (bigEndian ? 56 - 8 * i : 8 * i));
            block(h, buffer);
        }
    }

    // ---- SHA-1 (FIPS 180-4, 6.1) ----

    void Sha1Block(uint32_t h[5], const uint8_t block[64])
    {
        uint32_t w[80];
        for (int i = 0; i < 16; i++)
            w[i] = uint32_t(block[i * 4]) << 24 | uint32_t(block[i * 4 + 1]) << 16 | uint32_t(block[i * 4 + 2]) << 8 |
                   block[i * 4 + 3];
        for (int i = 16; i < 80; i++)
            w[i] = Rol(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
        uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4];
        for (int i = 0; i < 80; i++)
        {
            uint32_t f, k;
            if (i < 20)
                f = (b & c) | (~b & d), k = 0x5A827999;
            else if (i < 40)
                f = b ^ c ^ d, k = 0x6ED9EBA1;
            else if (i < 60)
                f = (b & c) | (b & d) | (c & d), k = 0x8F1BBCDC;
            else
                f = b ^ c ^ d, k = 0xCA62C1D6;
            const uint32_t t = Rol(a, 5) + f + e + k + w[i];
            e = d;
            d = c;
            c = Rol(b, 30);
            b = a;
            a = t;
        }
        h[0] += a;
        h[1] += b;
        h[2] += c;
        h[3] += d;
        h[4] += e;
    }

    void Sha1::Update(const void* data, size_t size)
    {
        Absorb(h_, buffer_, length_, data, size, [](uint32_t* h, const uint8_t* b) { Sha1Block(h, b); });
    }

    std::array<uint8_t, 20> Sha1::Final()
    {
        Pad(h_, buffer_, length_, true, [](uint32_t* h, const uint8_t* b) { Sha1Block(h, b); });
        std::array<uint8_t, 20> digest;
        for (int i = 0; i < 20; i++)
            digest[i] = uint8_t(h_[i / 4] >> (24 - 8 * (i % 4)));
        return digest;
    }

    std::array<uint8_t, 20> Sha1Of(Parts parts)
    {
        Sha1 s;
        for (const auto& [data, size] : parts)
            if (data && size)
                s.Update(data, size);
        return s.Final();
    }

    // ---- MD5 (RFC 1321) ----

    void Md5Block(uint32_t h[4], const uint8_t block[64])
    {
        // K[i] = floor(|sin(i + 1)| * 2^32) (RFC 1321 3.4).
        static const std::array<uint32_t, 64> k = [] {
            std::array<uint32_t, 64> t{};
            for (int i = 0; i < 64; i++)
                t[i] = uint32_t(std::fabs(std::sin(double(i + 1))) * 4294967296.0);
            return t;
        }();
        static const int r[64] = { 7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22,
                                   5, 9, 14, 20, 5, 9, 14, 20, 5, 9, 14, 20, 5, 9, 14, 20,
                                   4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23,
                                   6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21 };
        uint32_t m[16];
        for (int i = 0; i < 16; i++)
            m[i] = uint32_t(block[i * 4]) | uint32_t(block[i * 4 + 1]) << 8 | uint32_t(block[i * 4 + 2]) << 16 |
                   uint32_t(block[i * 4 + 3]) << 24;
        uint32_t a = h[0], b = h[1], c = h[2], d = h[3];
        for (int i = 0; i < 64; i++)
        {
            uint32_t f;
            int g;
            if (i < 16)
                f = (b & c) | (~b & d), g = i;
            else if (i < 32)
                f = (d & b) | (~d & c), g = (5 * i + 1) % 16;
            else if (i < 48)
                f = b ^ c ^ d, g = (3 * i + 5) % 16;
            else
                f = c ^ (b | ~d), g = (7 * i) % 16;
            const uint32_t t = d;
            d = c;
            c = b;
            b = b + Rol(a + f + k[i] + m[g], r[i]);
            a = t;
        }
        h[0] += a;
        h[1] += b;
        h[2] += c;
        h[3] += d;
    }

    void Md5::Update(const void* data, size_t size)
    {
        Absorb(h_, buffer_, length_, data, size, [](uint32_t* h, const uint8_t* b) { Md5Block(h, b); });
    }

    std::array<uint8_t, 16> Md5::Final()
    {
        Pad(h_, buffer_, length_, false, [](uint32_t* h, const uint8_t* b) { Md5Block(h, b); });
        std::array<uint8_t, 16> digest;
        for (int i = 0; i < 16; i++)
            digest[i] = uint8_t(h_[i / 4] >> (8 * (i % 4)));
        return digest;
    }

    std::array<uint8_t, 16> Md5Of(Parts parts)
    {
        Md5 s;
        for (const auto& [data, size] : parts)
            if (data && size)
                s.Update(data, size);
        return s.Final();
    }

    // ---- HMAC ----

    namespace
    {
        template <typename Hash>
        auto Hmac(Bytes key, Parts parts)
        {
            uint8_t k[64] = {};
            if (key.size() > 64)
            {
                Hash hashed;
                hashed.Update(key.data(), key.size());
                const auto digest = hashed.Final();
                std::memcpy(k, digest.data(), digest.size());
            }
            else if (!key.empty())
                std::memcpy(k, key.data(), key.size());
            uint8_t pad[64];
            for (int i = 0; i < 64; i++)
                pad[i] = k[i] ^ 0x36;
            Hash inner;
            inner.Update(pad, 64);
            for (const auto& [data, size] : parts)
                if (data && size)
                    inner.Update(data, size);
            const auto innerDigest = inner.Final();
            for (int i = 0; i < 64; i++)
                pad[i] = k[i] ^ 0x5C;
            Hash outer;
            outer.Update(pad, 64);
            outer.Update(innerDigest.data(), innerDigest.size());
            return outer.Final();
        }
    }

    std::array<uint8_t, 20> HmacSha1(Bytes key, Parts parts) { return Hmac<Sha1>(key, parts); }
    std::array<uint8_t, 16> HmacMd5(Bytes key, Parts parts) { return Hmac<Md5>(key, parts); }

    // ---- AES (FIPS 197) ----

    namespace
    {
        uint8_t Mul(uint8_t a, uint8_t b)
        {
            uint8_t r = 0;
            while (b)
            {
                if (b & 1)
                    r ^= a;
                a = uint8_t((a << 1) ^ (a & 0x80 ? 0x1B : 0));
                b >>= 1;
            }
            return r;
        }

        struct Boxes
        {
            uint8_t s[256], inverse[256];
        };

        // The S-box: the multiplicative inverse in GF(2^8), then the affine map (5.1.1).
        const Boxes& AesBoxes()
        {
            static const Boxes boxes = [] {
                Boxes b{};
                for (int x = 0; x < 256; x++)
                {
                    uint8_t inv = 0;
                    for (int y = 1; y < 256 && x; y++)
                        if (Mul(uint8_t(x), uint8_t(y)) == 1)
                        {
                            inv = uint8_t(y);
                            break;
                        }
                    uint8_t r = inv, t = inv;
                    for (int i = 0; i < 4; i++)
                    {
                        t = uint8_t((t << 1) | (t >> 7));
                        r ^= t;
                    }
                    b.s[x] = r ^ 0x63;
                    b.inverse[b.s[x]] = uint8_t(x);
                }
                return b;
            }();
            return boxes;
        }

        void AddRoundKey(uint8_t s[16], const uint8_t* k)
        {
            for (int i = 0; i < 16; i++)
                s[i] ^= k[i];
        }

        // The state is column-major (byte r + 4c is row r, column c), as the input bytes are.
        void ShiftRows(uint8_t s[16], bool inverse)
        {
            uint8_t t[16];
            for (int r = 0; r < 4; r++)
                for (int c = 0; c < 4; c++)
                    t[r + 4 * c] = inverse ? s[r + 4 * ((c + 4 - r) % 4)] : s[r + 4 * ((c + r) % 4)];
            std::memcpy(s, t, 16);
        }

        void MixColumns(uint8_t s[16], bool inverse)
        {
            for (int c = 0; c < 4; c++)
            {
                uint8_t* a = s + 4 * c;
                const uint8_t a0 = a[0], a1 = a[1], a2 = a[2], a3 = a[3];
                if (!inverse)
                {
                    a[0] = Mul(a0, 2) ^ Mul(a1, 3) ^ a2 ^ a3;
                    a[1] = a0 ^ Mul(a1, 2) ^ Mul(a2, 3) ^ a3;
                    a[2] = a0 ^ a1 ^ Mul(a2, 2) ^ Mul(a3, 3);
                    a[3] = Mul(a0, 3) ^ a1 ^ a2 ^ Mul(a3, 2);
                }
                else
                {
                    a[0] = Mul(a0, 14) ^ Mul(a1, 11) ^ Mul(a2, 13) ^ Mul(a3, 9);
                    a[1] = Mul(a0, 9) ^ Mul(a1, 14) ^ Mul(a2, 11) ^ Mul(a3, 13);
                    a[2] = Mul(a0, 13) ^ Mul(a1, 9) ^ Mul(a2, 14) ^ Mul(a3, 11);
                    a[3] = Mul(a0, 11) ^ Mul(a1, 13) ^ Mul(a2, 9) ^ Mul(a3, 14);
                }
            }
        }
    }

    Aes::Aes(Bytes key)
    {
        const int nk = int(key.size() / 4);
        rounds_ = nk + 6;
        const uint8_t* s = AesBoxes().s;
        uint8_t* w = &keys_[0][0];
        std::memcpy(w, key.data(), key.size());
        uint8_t rcon = 1;
        for (int i = nk; i < 4 * (rounds_ + 1); i++)
        {
            uint8_t t[4] = { w[(i - 1) * 4], w[(i - 1) * 4 + 1], w[(i - 1) * 4 + 2], w[(i - 1) * 4 + 3] };
            if (i % nk == 0)
            {
                const uint8_t first = t[0];
                t[0] = uint8_t(s[t[1]] ^ rcon);
                t[1] = s[t[2]];
                t[2] = s[t[3]];
                t[3] = s[first];
                rcon = Mul(rcon, 2);
            }
            else if (nk > 6 && i % nk == 4)
                for (uint8_t& b : t)
                    b = s[b];
            for (int j = 0; j < 4; j++)
                w[i * 4 + j] = w[(i - nk) * 4 + j] ^ t[j];
        }
    }

    void Aes::Encrypt(const uint8_t in[16], uint8_t out[16]) const
    {
        const uint8_t* box = AesBoxes().s;
        uint8_t s[16];
        std::memcpy(s, in, 16);
        AddRoundKey(s, keys_[0]);
        for (int round = 1; round <= rounds_; round++)
        {
            for (uint8_t& b : s)
                b = box[b];
            ShiftRows(s, false);
            if (round != rounds_)
                MixColumns(s, false);
            AddRoundKey(s, keys_[round]);
        }
        std::memcpy(out, s, 16);
    }

    void Aes::Decrypt(const uint8_t in[16], uint8_t out[16]) const
    {
        const uint8_t* box = AesBoxes().inverse;
        uint8_t s[16];
        std::memcpy(s, in, 16);
        AddRoundKey(s, keys_[rounds_]);
        for (int round = rounds_ - 1; round >= 0; round--)
        {
            ShiftRows(s, true);
            for (uint8_t& b : s)
                b = box[b];
            AddRoundKey(s, keys_[round]);
            if (round != 0)
                MixColumns(s, true);
        }
        std::memcpy(out, s, 16);
    }

    // ---- DES (FIPS 46-3) ----

    namespace
    {
        // Bit 1 is the most significant of `width` bits (the standard's numbering).
        uint64_t Permute(uint64_t in, int width, const uint8_t* table, int count)
        {
            uint64_t out = 0;
            for (int i = 0; i < count; i++)
                out = (out << 1) | ((in >> (width - table[i])) & 1);
            return out;
        }

        const uint8_t kIp[64] = { 58, 50, 42, 34, 26, 18, 10, 2, 60, 52, 44, 36, 28, 20, 12, 4,
                                  62, 54, 46, 38, 30, 22, 14, 6, 64, 56, 48, 40, 32, 24, 16, 8,
                                  57, 49, 41, 33, 25, 17, 9,  1, 59, 51, 43, 35, 27, 19, 11, 3,
                                  61, 53, 45, 37, 29, 21, 13, 5, 63, 55, 47, 39, 31, 23, 15, 7 };
        const uint8_t kFp[64] = { 40, 8, 48, 16, 56, 24, 64, 32, 39, 7, 47, 15, 55, 23, 63, 31,
                                  38, 6, 46, 14, 54, 22, 62, 30, 37, 5, 45, 13, 53, 21, 61, 29,
                                  36, 4, 44, 12, 52, 20, 60, 28, 35, 3, 43, 11, 51, 19, 59, 27,
                                  34, 2, 42, 10, 50, 18, 58, 26, 33, 1, 41, 9,  49, 17, 57, 25 };
        const uint8_t kE[48] = { 32, 1,  2,  3,  4,  5,  4,  5,  6,  7,  8,  9,  8,  9,  10, 11,
                                 12, 13, 12, 13, 14, 15, 16, 17, 16, 17, 18, 19, 20, 21, 20, 21,
                                 22, 23, 24, 25, 24, 25, 26, 27, 28, 29, 28, 29, 30, 31, 32, 1 };
        const uint8_t kP[32] = { 16, 7, 20, 21, 29, 12, 28, 17, 1,  15, 23, 26, 5,  18, 31, 10,
                                 2,  8, 24, 14, 32, 27, 3,  9,  19, 13, 30, 6,  22, 11, 4,  25 };
        const uint8_t kPc1[56] = { 57, 49, 41, 33, 25, 17, 9,  1,  58, 50, 42, 34, 26, 18,
                                   10, 2,  59, 51, 43, 35, 27, 19, 11, 3,  60, 52, 44, 36,
                                   63, 55, 47, 39, 31, 23, 15, 7,  62, 54, 46, 38, 30, 22,
                                   14, 6,  61, 53, 45, 37, 29, 21, 13, 5,  28, 20, 12, 4 };
        const uint8_t kPc2[48] = { 14, 17, 11, 24, 1,  5,  3,  28, 15, 6,  21, 10,
                                   23, 19, 12, 4,  26, 8,  16, 7,  27, 20, 13, 2,
                                   41, 52, 31, 37, 47, 55, 30, 40, 51, 45, 33, 48,
                                   44, 49, 39, 56, 34, 53, 46, 42, 50, 36, 29, 32 };
        const uint8_t kShifts[16] = { 1, 1, 2, 2, 2, 2, 2, 2, 1, 2, 2, 2, 2, 2, 2, 1 };
        const uint8_t kS[8][64] = {
            { 14, 4,  13, 1, 2,  15, 11, 8,  3,  10, 6,  12, 5,  9,  0, 7,  0,  15, 7,  4,  14, 2,  13, 1,  10, 6, 12, 11,
              9,  5,  3,  8, 4,  1,  14, 8,  13, 6,  2,  11, 15, 12, 9, 7,  3,  10, 5,  0,  15, 12, 8,  2,  4, 9, 1,  7,
              5,  11, 3,  14, 10, 0, 6,  13 },
            { 15, 1,  8,  14, 6,  11, 3,  4,  9,  7, 2,  13, 12, 0, 5,  10, 3,  13, 4,  7,  15, 2,  8,  14, 12, 0, 1,  10,
              6,  9,  11, 5,  0,  14, 7,  11, 10, 4, 13, 1,  5,  8, 12, 6,  9,  3,  2,  15, 13, 8,  10, 1,  3, 15, 4,  2,
              11, 6,  7,  12, 0,  5,  14, 9 },
            { 10, 0,  9,  14, 6, 3,  15, 5,  1,  13, 12, 7,  11, 4,  2,  8,  13, 7,  0,  9,  3,  4,  6,  10, 2,  8, 5,  14,
              12, 11, 15, 1,  13, 6, 4,  9,  8,  15, 3,  0,  11, 1, 2,  12, 5,  10, 14, 7,  1,  10, 13, 0,  6, 9, 8,  7,
              4,  15, 14, 3,  11, 5, 2,  12 },
            { 7,  13, 14, 3,  0,  6,  9,  10, 1,  2, 8,  5,  11, 12, 4,  15, 13, 8,  11, 5,  6,  15, 0,  3,  4,  7, 2,  12,
              1,  10, 14, 9,  10, 6,  9,  0,  12, 11, 7, 13, 15, 1,  3,  14, 5,  2,  8,  4,  3,  15, 0,  6,  10, 1, 13, 8,
              9,  4,  5,  11, 12, 7,  2,  14 },
            { 2,  12, 4,  1,  7,  10, 11, 6,  8,  5,  3,  15, 13, 0, 14, 9,  14, 11, 2,  12, 4,  7,  13, 1,  5,  0, 15, 10,
              3,  9,  8,  6,  4,  2,  1,  11, 10, 13, 7,  8,  15, 9, 12, 5,  6,  3,  0,  14, 11, 8,  12, 7,  1, 14, 2,  13,
              6,  15, 0,  9,  10, 4,  5,  3 },
            { 12, 1,  10, 15, 9,  2,  6,  8,  0,  13, 3,  4,  14, 7, 5,  11, 10, 15, 4,  2,  7,  12, 9,  5,  6,  1, 13, 14,
              0,  11, 3,  8,  9,  14, 15, 5,  2,  8,  12, 3,  7,  0, 4,  10, 1,  13, 11, 6,  4,  3,  2,  12, 9, 5,  15, 10,
              11, 14, 1,  7,  6,  0,  8,  13 },
            { 4,  11, 2,  14, 15, 0, 8,  13, 3,  12, 9,  7,  5,  10, 6,  1,  13, 0,  11, 7,  4,  9,  1,  10, 14, 3, 5,  12,
              2,  15, 8,  6,  1,  4, 11, 13, 12, 3,  7,  14, 10, 15, 6, 8,  0,  5,  9,  2,  6,  11, 13, 8,  1, 4, 10, 7,
              9,  5,  0,  15, 14, 2, 3,  12 },
            { 13, 2,  8,  4,  6,  15, 11, 1,  10, 9,  3,  14, 5,  0,  12, 7,  1,  15, 13, 8,  10, 3,  7,  4,  12, 5, 6,  11,
              0,  14, 9,  2,  7,  11, 4,  1,  9,  12, 14, 2,  0,  6, 10, 13, 15, 3,  5,  8,  2,  1,  14, 7,  4, 10, 8,  13,
              15, 12, 9,  0,  3,  5,  6,  11 },
        };

        uint64_t LoadBe64(const uint8_t* p)
        {
            uint64_t v = 0;
            for (int i = 0; i < 8; i++)
                v = (v << 8) | p[i];
            return v;
        }

        void StoreBe64(uint8_t* p, uint64_t v)
        {
            for (int i = 0; i < 8; i++)
                p[i] = uint8_t(v >> (56 - 8 * i));
        }

        uint32_t Feistel(uint32_t r, uint64_t subkey)
        {
            const uint64_t x = Permute(r, 32, kE, 48) ^ subkey;
            uint32_t out = 0;
            for (int i = 0; i < 8; i++)
            {
                const unsigned six = unsigned(x >> (42 - 6 * i)) & 0x3F;
                const unsigned row = ((six >> 4) & 2) | (six & 1), column = (six >> 1) & 0xF;
                out = (out << 4) | kS[i][row * 16 + column];
            }
            return uint32_t(Permute(out, 32, kP, 32));
        }
    }

    Des::Des(const uint8_t key[8])
    {
        const uint64_t cd = Permute(LoadBe64(key), 64, kPc1, 56);
        uint32_t c = uint32_t(cd >> 28) & 0xFFFFFFF, d = uint32_t(cd) & 0xFFFFFFF;
        for (int round = 0; round < 16; round++)
        {
            const int n = kShifts[round];
            c = ((c << n) | (c >> (28 - n))) & 0xFFFFFFF;
            d = ((d << n) | (d >> (28 - n))) & 0xFFFFFFF;
            subkeys_[round] = Permute(uint64_t(c) << 28 | d, 56, kPc2, 48);
        }
    }

    void Des::Run(const uint8_t in[8], uint8_t out[8], bool decrypt) const
    {
        const uint64_t block = Permute(LoadBe64(in), 64, kIp, 64);
        uint32_t l = uint32_t(block >> 32), r = uint32_t(block);
        for (int round = 0; round < 16; round++)
        {
            const uint32_t next = l ^ Feistel(r, subkeys_[decrypt ? 15 - round : round]);
            l = r;
            r = next;
        }
        StoreBe64(out, Permute(uint64_t(r) << 32 | l, 64, kFp, 64));
    }

    Des3::Des3(Bytes key) : k1_(key.data()), k2_(key.data() + 8), k3_(key.size() >= 24 ? key.data() + 16 : key.data())
    {
    }

    void Des3::Encrypt(const uint8_t in[8], uint8_t out[8]) const
    {
        uint8_t t[8];
        k1_.Encrypt(in, t);
        k2_.Decrypt(t, t);
        k3_.Encrypt(t, out);
    }

    void Des3::Decrypt(const uint8_t in[8], uint8_t out[8]) const
    {
        uint8_t t[8];
        k3_.Decrypt(in, t);
        k2_.Encrypt(t, t);
        k1_.Decrypt(t, out);
    }

    // ---- RSA: Montgomery exponentiation on 32-bit limbs, least significant first ----

    namespace
    {
        using Limbs = std::vector<uint32_t>;

        Limbs FromBytes(Bytes bytes, size_t count)
        {
            Limbs out(count, 0);
            for (size_t i = 0; i < bytes.size() && i / 4 < count; i++)
                out[i / 4] |= uint32_t(bytes[bytes.size() - 1 - i]) << (8 * (i % 4));
            return out;
        }

        // a >= b, both `n` limbs.
        bool AtLeast(const uint32_t* a, const uint32_t* b, size_t n)
        {
            for (size_t i = n; i-- > 0;)
                if (a[i] != b[i])
                    return a[i] > b[i];
            return true;
        }

        void Subtract(uint32_t* a, const uint32_t* b, size_t n)
        {
            uint64_t borrow = 0;
            for (size_t i = 0; i < n; i++)
            {
                const uint64_t d = uint64_t(a[i]) - b[i] - borrow;
                a[i] = uint32_t(d);
                borrow = (d >> 63) & 1;
            }
        }

        struct Montgomery
        {
            Limbs n;
            uint32_t n0 = 0; // -n^-1 mod 2^32

            explicit Montgomery(Limbs modulus) : n(std::move(modulus))
            {
                uint32_t inv = 1; // Newton: inv = n[0]^-1 mod 2^32
                for (int i = 0; i < 5; i++)
                    inv *= 2 - n[0] * inv;
                n0 = 0 - inv;
            }

            // a * b * R^-1 mod n (CIOS).
            Limbs Multiply(const Limbs& a, const Limbs& b) const
            {
                const size_t s = n.size();
                Limbs t(s + 2, 0);
                for (size_t i = 0; i < s; i++)
                {
                    uint64_t carry = 0;
                    for (size_t j = 0; j < s; j++)
                    {
                        const uint64_t v = uint64_t(t[j]) + uint64_t(a[j]) * b[i] + carry;
                        t[j] = uint32_t(v);
                        carry = v >> 32;
                    }
                    uint64_t v = uint64_t(t[s]) + carry;
                    t[s] = uint32_t(v);
                    t[s + 1] = uint32_t(v >> 32);
                    const uint32_t m = t[0] * n0;
                    carry = (uint64_t(t[0]) + uint64_t(m) * n[0]) >> 32;
                    for (size_t j = 1; j < s; j++)
                    {
                        v = uint64_t(t[j]) + uint64_t(m) * n[j] + carry;
                        t[j - 1] = uint32_t(v);
                        carry = v >> 32;
                    }
                    v = uint64_t(t[s]) + carry;
                    t[s - 1] = uint32_t(v);
                    t[s] = t[s + 1] + uint32_t(v >> 32);
                }
                if (t[s] || AtLeast(t.data(), n.data(), s))
                    Subtract(t.data(), n.data(), s); // the borrow out of the top cancels t[s]
                t.resize(s);
                return t;
            }
        };

        // x mod n for any x: bit by bit, doubling and subtracting.
        Limbs Reduce(Bytes x, const Limbs& n)
        {
            const size_t s = n.size();
            Limbs r(s + 1, 0);
            for (uint8_t byte : x)
                for (int bit = 7; bit >= 0; bit--)
                {
                    uint32_t carry = (byte >> bit) & 1;
                    for (size_t i = 0; i <= s; i++)
                    {
                        const uint32_t next = r[i] >> 31;
                        r[i] = (r[i] << 1) | carry;
                        carry = next;
                    }
                    if (r[s] || AtLeast(r.data(), n.data(), s))
                    {
                        Subtract(r.data(), n.data(), s);
                        r[s] = 0;
                    }
                }
            r.resize(s);
            return r;
        }
    }

    std::vector<uint8_t> ModExp(Bytes base, Bytes exponent, Bytes modulus)
    {
        const size_t s = (modulus.size() + 3) / 4;
        const Montgomery m(FromBytes(modulus, s));
        // R^2 mod n, R = 2^(32 s): 1 followed by 64 s zero bits, reduced.
        std::vector<uint8_t> r2(8 * s + 1, 0);
        r2[0] = 1;
        const Limbs rr = Reduce(r2, m.n);
        Limbs one(s, 0);
        one[0] = 1;
        const Limbs b = m.Multiply(Reduce(base, m.n), rr);
        Limbs x = m.Multiply(one, rr); // R mod n: 1 in Montgomery form
        for (uint8_t byte : exponent)
            for (int bit = 7; bit >= 0; bit--)
            {
                x = m.Multiply(x, x);
                if ((byte >> bit) & 1)
                    x = m.Multiply(x, b);
            }
        x = m.Multiply(x, one);
        std::vector<uint8_t> out(modulus.size());
        for (size_t i = 0; i < out.size(); i++)
            out[out.size() - 1 - i] = uint8_t(x[i / 4] >> (8 * (i % 4)));
        return out;
    }

    void Wipe(void* data, size_t size)
    {
        volatile uint8_t* p = static_cast<volatile uint8_t*>(data);
        while (size--)
            *p++ = 0;
    }
}
