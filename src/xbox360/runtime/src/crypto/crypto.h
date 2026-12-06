#pragma once

// Hashes, ciphers and RSA in plain C++ (docs/xbox360/runtime.md, 2.7, slice 3): what the kernel's XeCrypt exports, the
// profile store, the keyvault and the content importer compute. No system library: the same code on every host.
// Checked against the published test vectors (FIPS 180, RFC 1321, RFC 2202 / 2104, FIPS 197, FIPS 46 / SP 800-67).

#include <array>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <span>
#include <utility>
#include <vector>

namespace crypto
{
    using Bytes = std::span<const uint8_t>;
    // Pieces of one message, hashed one after the other (a null or empty piece is skipped).
    using Parts = std::initializer_list<std::pair<const void*, size_t>>;

    // The compression functions, for states kept in guest memory (the kernel's XECRYPT_*_STATE): one 64-byte block into
    // the chaining words.
    void Sha1Block(uint32_t h[5], const uint8_t block[64]);
    void Md5Block(uint32_t h[4], const uint8_t block[64]);

    // ---- SHA-1 ----

    class Sha1
    {
    public:
        static constexpr size_t kDigestSize = 20, kBlockSize = 64;
        void Update(const void* data, size_t size);
        std::array<uint8_t, 20> Final();

    private:
        uint32_t h_[5] = { 0x67452301, 0xEFCDAB89, 0x98BADCFE, 0x10325476, 0xC3D2E1F0 };
        uint8_t buffer_[64] = {};
        uint64_t length_ = 0;
    };
    std::array<uint8_t, 20> Sha1Of(Parts parts);

    // ---- MD5 ----

    class Md5
    {
    public:
        static constexpr size_t kDigestSize = 16, kBlockSize = 64;
        void Update(const void* data, size_t size);
        std::array<uint8_t, 16> Final();

    private:
        uint32_t h_[4] = { 0x67452301, 0xEFCDAB89, 0x98BADCFE, 0x10325476 };
        uint8_t buffer_[64] = {};
        uint64_t length_ = 0;
    };
    std::array<uint8_t, 16> Md5Of(Parts parts);

    // ---- HMAC (RFC 2104) over the concatenated parts ----

    std::array<uint8_t, 20> HmacSha1(Bytes key, Parts parts);
    std::array<uint8_t, 16> HmacMd5(Bytes key, Parts parts);

    // ---- block ciphers, one block at a time (ECB; callers chain CBC themselves) ----

    // AES with a 16-, 24- or 32-byte key.
    class Aes
    {
    public:
        explicit Aes(Bytes key);
        void Encrypt(const uint8_t in[16], uint8_t out[16]) const;
        void Decrypt(const uint8_t in[16], uint8_t out[16]) const;

        int Rounds() const { return rounds_; }
        const uint8_t* RoundKey(int round) const { return keys_[round]; }

    private:
        uint8_t keys_[15][16] = {}; // the FIPS-197 key expansion, one 16-byte round key per round
        int rounds_ = 0;
    };

    // DES with an 8-byte key (parity bits ignored).
    class Des
    {
    public:
        explicit Des(const uint8_t key[8]);
        void Encrypt(const uint8_t in[8], uint8_t out[8]) const { Run(in, out, false); }
        void Decrypt(const uint8_t in[8], uint8_t out[8]) const { Run(in, out, true); }

    private:
        void Run(const uint8_t in[8], uint8_t out[8], bool decrypt) const;
        uint64_t subkeys_[16] = {};
    };

    // Triple DES (EDE) with a 24-byte key (K1, K2, K3); a 16-byte key means K3 = K1.
    class Des3
    {
    public:
        explicit Des3(Bytes key);
        void Encrypt(const uint8_t in[8], uint8_t out[8]) const;
        void Decrypt(const uint8_t in[8], uint8_t out[8]) const;

    private:
        Des k1_, k2_, k3_;
    };

    // ---- RSA ----

    // base ^ exponent mod modulus on big-endian byte strings; the result has the modulus's length. The modulus must be
    // odd and nonzero (an RSA modulus is).
    std::vector<uint8_t> ModExp(Bytes base, Bytes exponent, Bytes modulus);

    // Zeroes secret bytes in a way the compiler cannot drop (memory that is about to be freed).
    void Wipe(void* data, size_t size);
}
