// core/crypto_own.hpp -- AES, DES, 3DES and RSA written here, for a system that has none of its own to call: Windows before Vista
// (crypto_cipher_win.cpp chooses), and AES-GCM for CodeBreaker's own TLS (tls.hpp). They do what cb::crypto's do (crypto.hpp), byte for byte; callers use those.
#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <vector>

#include "core/bytes.hpp"
#include "core/crypto.hpp"
#include "core/natural.hpp"

namespace cb::crypto::own {

// AES (FIPS 197) with a key of 16, 24 or 32 bytes; UsageError for any other size.
class Aes {
public:
    static constexpr std::size_t kBlock = 16;
    explicit Aes(ByteView key);
    void encrypt(const std::uint8_t* in, std::uint8_t* out) const;   // one block; in and out may be the same
    void decrypt(const std::uint8_t* in, std::uint8_t* out) const;

private:
    int rounds_ = 0;
    std::array<std::uint32_t, 60> encrypt_{}, decrypt_{};
};

// DES (FIPS 46-3) with a key of 8 bytes, and 3DES with two (16) or three (24); UsageError for any other size.
class Des {
public:
    static constexpr std::size_t kBlock = 8;
    explicit Des(ByteView key);
    void encrypt(const std::uint8_t* in, std::uint8_t* out) const;
    void decrypt(const std::uint8_t* in, std::uint8_t* out) const;

private:
    using Schedule = std::array<std::array<std::uint8_t, 8>, 16>;   // sixteen rounds of eight 6-bit pieces
    static Schedule schedule(ByteView key);
    static void run(const Schedule& keys, bool backwards, std::uint32_t& left, std::uint32_t& right);
    void block(const std::uint8_t* in, std::uint8_t* out, bool encrypt) const;
    std::array<Schedule, 3> keys_{};
    bool triple_ = false;
};

// Whole blocks through `cipher`; with a chaining value `iv` (CBC) it is left as the next call's, with nullptr each block stands alone (ECB).
Bytes run_blocks(const Aes& cipher, ByteView data, bool encrypt, Bytes* iv);
Bytes run_blocks(const Des& cipher, ByteView data, bool encrypt, Bytes* iv);

// AES in Galois/counter mode (NIST SP 800-38D) with nonces of 12 bytes and tags of 16: what TLS seals its records with.
class AesGcm {
public:
    static constexpr std::size_t kNonce = 12, kTag = 16;
    explicit AesGcm(ByteView key);   // 16 or 32 bytes
    // The ciphertext of `data` and then the tag, which also vouches for `extra`.
    Bytes seal(ByteView nonce, ByteView extra, ByteView data) const;
    // The data of what seal() made; nullopt if a byte of it, of `extra` or of the nonce is not what was sealed.
    std::optional<Bytes> open(ByteView nonce, ByteView extra, ByteView sealed) const;

private:
    struct Block {
        std::uint64_t high = 0, low = 0;
    };
    std::array<std::uint8_t, 16> tag(ByteView nonce, ByteView extra, ByteView ciphertext) const;
    void hash(Block& state, ByteView data) const;
    void apply_keystream(ByteView nonce, ByteView in, std::uint8_t* out) const;
    Aes cipher_;
    std::vector<Block> table_;   // the hash key times each value of each of a block's 16 bytes
};

// The three of crypto.hpp, with the same meaning.
RsaNumbers rsa_generate(unsigned bits, RandomSource& random = os_random());
std::optional<Bytes> rsa_sign_sha1(ByteView e, ByteView n, ByteView p, ByteView q, ByteView digest);
bool rsa_verify_sha1(ByteView e, ByteView n, ByteView digest, ByteView signature);

}  // namespace cb::crypto::own
