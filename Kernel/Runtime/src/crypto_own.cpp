// cb-unity: alone
// AES, DES, 3DES and RSA in plain C++ (crypto_own.hpp).
#include "core/crypto_own.hpp"

#include <algorithm>
#include <bit>
#include <cstring>

#include "core/error.hpp"

namespace cb::crypto::own {

namespace {

std::uint32_t load_be(const std::uint8_t* p) {
    return static_cast<std::uint32_t>(p[0]) << 24 | static_cast<std::uint32_t>(p[1]) << 16 | static_cast<std::uint32_t>(p[2]) << 8 | static_cast<std::uint32_t>(p[3]);
}

void store_be(std::uint8_t* p, std::uint32_t v) {
    p[0] = static_cast<std::uint8_t>(v >> 24);
    p[1] = static_cast<std::uint8_t>(v >> 16);
    p[2] = static_cast<std::uint8_t>(v >> 8);
    p[3] = static_cast<std::uint8_t>(v);
}

// ---- AES tables: the S-box from its definition (the inverse in GF(2^8), then the affine step), and each round's four steps joined ----

constexpr std::uint8_t times(std::uint8_t a, std::uint8_t b) {   // in GF(2^8) with x^8 + x^4 + x^3 + x + 1
    std::uint8_t r = 0;
    for (; b != 0; b = static_cast<std::uint8_t>(b >> 1)) {
        if (b & 1) r = static_cast<std::uint8_t>(r ^ a);
        a = static_cast<std::uint8_t>((a << 1) ^ ((a & 0x80) ? 0x1B : 0));
    }
    return r;
}

struct AesTables {
    std::array<std::uint8_t, 256> s{}, inverse{};
    std::array<std::array<std::uint32_t, 256>, 4> e{}, d{};   // e: SubBytes and MixColumns of a byte in each row; d: their inverses

    AesTables() {
        std::uint8_t p = 1, q = 1;   // p runs over the powers of 3, q over those of its inverse
        do {
            p = times(p, 3);
            q = times(q, 0xF6);
            s[p] = static_cast<std::uint8_t>(q ^ std::rotl(q, 1) ^ std::rotl(q, 2) ^ std::rotl(q, 3) ^ std::rotl(q, 4) ^ 0x63);
        } while (p != 1);
        s[0] = 0x63;
        for (std::size_t i = 0; i < 256; ++i) inverse[s[i]] = static_cast<std::uint8_t>(i);
        for (std::size_t i = 0; i < 256; ++i) {
            const std::uint8_t a = s[i], b = inverse[i];
            const std::uint32_t mix = std::uint32_t{times(a, 2)} << 24 | std::uint32_t{a} << 16 | std::uint32_t{a} << 8 | times(a, 3);
            const std::uint32_t unmix = std::uint32_t{times(b, 14)} << 24 | std::uint32_t{times(b, 9)} << 16 | std::uint32_t{times(b, 13)} << 8 | times(b, 11);
            for (std::size_t row = 0; row < 4; ++row) {
                e[row][i] = std::rotr(mix, static_cast<int>(8 * row));
                d[row][i] = std::rotr(unmix, static_cast<int>(8 * row));
            }
        }
    }
};

const AesTables& aes_tables() {
    static const AesTables tables;
    return tables;
}

std::uint8_t byte_of(std::uint32_t v, int from_top) { return static_cast<std::uint8_t>(v >> (24 - 8 * from_top)); }

std::uint32_t substitute(const std::array<std::uint8_t, 256>& box, std::uint32_t a, std::uint32_t b, std::uint32_t c, std::uint32_t d) {
    return std::uint32_t{box[byte_of(a, 0)]} << 24 | std::uint32_t{box[byte_of(b, 1)]} << 16 | std::uint32_t{box[byte_of(c, 2)]} << 8 | box[byte_of(d, 3)];
}

}  // namespace

Aes::Aes(ByteView key) {
    if (key.size() != 16 && key.size() != 24 && key.size() != 32) throw UsageError("an AES key is 16, 24 or 32 bytes");
    const AesTables& t = aes_tables();
    const std::size_t words = key.size() / 4;
    rounds_ = static_cast<int>(words) + 6;
    const std::size_t total = 4 * (static_cast<std::size_t>(rounds_) + 1);
    for (std::size_t i = 0; i < words; ++i) encrypt_[i] = load_be(key.data() + 4 * i);
    std::uint8_t round_constant = 1;
    for (std::size_t i = words; i < total; ++i) {
        std::uint32_t v = encrypt_[i - 1];
        if (i % words == 0) {
            v = std::rotl(v, 8);
            v = substitute(t.s, v, v, v, v) ^ std::uint32_t{round_constant} << 24;
            round_constant = times(round_constant, 2);
        } else if (words > 6 && i % words == 4) {
            v = substitute(t.s, v, v, v, v);
        }
        encrypt_[i] = encrypt_[i - words] ^ v;
    }
    // decryption goes through the rounds backwards, its middle keys through the inverse of MixColumns (d undoes the S-box first, so it is put back)
    for (std::size_t round = 0; round <= static_cast<std::size_t>(rounds_); ++round) {
        for (std::size_t i = 0; i < 4; ++i) {
            const std::uint32_t v = encrypt_[4 * (static_cast<std::size_t>(rounds_) - round) + i];
            decrypt_[4 * round + i] = round == 0 || round == static_cast<std::size_t>(rounds_)
                                          ? v
                                          : t.d[0][t.s[byte_of(v, 0)]] ^ t.d[1][t.s[byte_of(v, 1)]] ^ t.d[2][t.s[byte_of(v, 2)]] ^ t.d[3][t.s[byte_of(v, 3)]];
        }
    }
}

void Aes::encrypt(const std::uint8_t* in, std::uint8_t* out) const {
    const AesTables& t = aes_tables();
    const std::uint32_t* k = encrypt_.data();
    std::uint32_t a = load_be(in) ^ k[0], b = load_be(in + 4) ^ k[1], c = load_be(in + 8) ^ k[2], d = load_be(in + 12) ^ k[3];
    const auto column = [&t](std::uint32_t w, std::uint32_t x, std::uint32_t y, std::uint32_t z) {
        return t.e[0][byte_of(w, 0)] ^ t.e[1][byte_of(x, 1)] ^ t.e[2][byte_of(y, 2)] ^ t.e[3][byte_of(z, 3)];
    };
    for (int round = 1; round < rounds_; ++round) {
        k += 4;
        const std::uint32_t na = column(a, b, c, d) ^ k[0], nb = column(b, c, d, a) ^ k[1], nc = column(c, d, a, b) ^ k[2], nd = column(d, a, b, c) ^ k[3];
        a = na, b = nb, c = nc, d = nd;
    }
    k += 4;
    store_be(out, substitute(t.s, a, b, c, d) ^ k[0]);
    store_be(out + 4, substitute(t.s, b, c, d, a) ^ k[1]);
    store_be(out + 8, substitute(t.s, c, d, a, b) ^ k[2]);
    store_be(out + 12, substitute(t.s, d, a, b, c) ^ k[3]);
}

void Aes::decrypt(const std::uint8_t* in, std::uint8_t* out) const {
    const AesTables& t = aes_tables();
    const std::uint32_t* k = decrypt_.data();
    std::uint32_t a = load_be(in) ^ k[0], b = load_be(in + 4) ^ k[1], c = load_be(in + 8) ^ k[2], d = load_be(in + 12) ^ k[3];
    const auto column = [&t](std::uint32_t w, std::uint32_t x, std::uint32_t y, std::uint32_t z) {
        return t.d[0][byte_of(w, 0)] ^ t.d[1][byte_of(x, 1)] ^ t.d[2][byte_of(y, 2)] ^ t.d[3][byte_of(z, 3)];
    };
    for (int round = 1; round < rounds_; ++round) {
        k += 4;
        const std::uint32_t na = column(a, d, c, b) ^ k[0], nb = column(b, a, d, c) ^ k[1], nc = column(c, b, a, d) ^ k[2], nd = column(d, c, b, a) ^ k[3];
        a = na, b = nb, c = nc, d = nd;
    }
    k += 4;
    store_be(out, substitute(t.inverse, a, d, c, b) ^ k[0]);
    store_be(out + 4, substitute(t.inverse, b, a, d, c) ^ k[1]);
    store_be(out + 8, substitute(t.inverse, c, b, a, d) ^ k[2]);
    store_be(out + 12, substitute(t.inverse, d, c, b, a) ^ k[3]);
}

// ---- DES -------------------------------------------------------------------------------------------------------------

namespace {

constexpr std::uint8_t kDesS[8][64] = {
    {14, 4, 13, 1, 2, 15, 11, 8, 3, 10, 6, 12, 5, 9, 0, 7, 0, 15, 7, 4, 14, 2, 13, 1, 10, 6, 12, 11, 9, 5, 3, 8,
     4, 1, 14, 8, 13, 6, 2, 11, 15, 12, 9, 7, 3, 10, 5, 0, 15, 12, 8, 2, 4, 9, 1, 7, 5, 11, 3, 14, 10, 0, 6, 13},
    {15, 1, 8, 14, 6, 11, 3, 4, 9, 7, 2, 13, 12, 0, 5, 10, 3, 13, 4, 7, 15, 2, 8, 14, 12, 0, 1, 10, 6, 9, 11, 5,
     0, 14, 7, 11, 10, 4, 13, 1, 5, 8, 12, 6, 9, 3, 2, 15, 13, 8, 10, 1, 3, 15, 4, 2, 11, 6, 7, 12, 0, 5, 14, 9},
    {10, 0, 9, 14, 6, 3, 15, 5, 1, 13, 12, 7, 11, 4, 2, 8, 13, 7, 0, 9, 3, 4, 6, 10, 2, 8, 5, 14, 12, 11, 15, 1,
     13, 6, 4, 9, 8, 15, 3, 0, 11, 1, 2, 12, 5, 10, 14, 7, 1, 10, 13, 0, 6, 9, 8, 7, 4, 15, 14, 3, 11, 5, 2, 12},
    {7, 13, 14, 3, 0, 6, 9, 10, 1, 2, 8, 5, 11, 12, 4, 15, 13, 8, 11, 5, 6, 15, 0, 3, 4, 7, 2, 12, 1, 10, 14, 9,
     10, 6, 9, 0, 12, 11, 7, 13, 15, 1, 3, 14, 5, 2, 8, 4, 3, 15, 0, 6, 10, 1, 13, 8, 9, 4, 5, 11, 12, 7, 2, 14},
    {2, 12, 4, 1, 7, 10, 11, 6, 8, 5, 3, 15, 13, 0, 14, 9, 14, 11, 2, 12, 4, 7, 13, 1, 5, 0, 15, 10, 3, 9, 8, 6,
     4, 2, 1, 11, 10, 13, 7, 8, 15, 9, 12, 5, 6, 3, 0, 14, 11, 8, 12, 7, 1, 14, 2, 13, 6, 15, 0, 9, 10, 4, 5, 3},
    {12, 1, 10, 15, 9, 2, 6, 8, 0, 13, 3, 4, 14, 7, 5, 11, 10, 15, 4, 2, 7, 12, 9, 5, 6, 1, 13, 14, 0, 11, 3, 8,
     9, 14, 15, 5, 2, 8, 12, 3, 7, 0, 4, 10, 1, 13, 11, 6, 4, 3, 2, 12, 9, 5, 15, 10, 11, 14, 1, 7, 6, 0, 8, 13},
    {4, 11, 2, 14, 15, 0, 8, 13, 3, 12, 9, 7, 5, 10, 6, 1, 13, 0, 11, 7, 4, 9, 1, 10, 14, 3, 5, 12, 2, 15, 8, 6,
     1, 4, 11, 13, 12, 3, 7, 14, 10, 15, 6, 8, 0, 5, 9, 2, 6, 11, 13, 8, 1, 4, 10, 7, 9, 5, 0, 15, 14, 2, 3, 12},
    {13, 2, 8, 4, 6, 15, 11, 1, 10, 9, 3, 14, 5, 0, 12, 7, 1, 15, 13, 8, 10, 3, 7, 4, 12, 5, 6, 11, 0, 14, 9, 2,
     7, 11, 4, 1, 9, 12, 14, 2, 0, 6, 10, 13, 15, 3, 5, 8, 2, 1, 14, 7, 4, 10, 8, 13, 15, 12, 9, 0, 3, 5, 6, 11}};
constexpr std::uint8_t kDesP[32] = {16, 7, 20, 21, 29, 12, 28, 17, 1, 15, 23, 26, 5, 18, 31, 10, 2, 8, 24, 14, 32, 27, 3, 9, 19, 13, 30, 6, 22, 11, 4, 25};
constexpr std::uint8_t kDesPc1[56] = {57, 49, 41, 33, 25, 17, 9, 1, 58, 50, 42, 34, 26, 18, 10, 2, 59, 51, 43, 35, 27, 19, 11, 3, 60, 52, 44, 36,
                                      63, 55, 47, 39, 31, 23, 15, 7, 62, 54, 46, 38, 30, 22, 14, 6, 61, 53, 45, 37, 29, 21, 13, 5, 28, 20, 12, 4};
constexpr std::uint8_t kDesPc2[48] = {14, 17, 11, 24, 1, 5, 3, 28, 15, 6, 21, 10, 23, 19, 12, 4, 26, 8, 16, 7, 27, 20, 13, 2,
                                      41, 52, 31, 37, 47, 55, 30, 40, 51, 45, 33, 48, 44, 49, 39, 56, 34, 53, 46, 42, 50, 36, 29, 32};
constexpr std::uint8_t kDesShifts[16] = {1, 1, 2, 2, 2, 2, 2, 2, 1, 2, 2, 2, 2, 2, 2, 1};

using DesTables = std::array<std::array<std::uint32_t, 64>, 8>;   // each S-box's output, already through the permutation P

const DesTables& des_tables() {
    static const DesTables tables = [] {
        DesTables t{};
        for (std::size_t box = 0; box < 8; ++box) {
            for (std::uint32_t in = 0; in < 64; ++in) {
                const std::uint32_t row = (in >> 4 & 2) | (in & 1), column = in >> 1 & 15;
                const std::uint32_t before = std::uint32_t{kDesS[box][16 * row + column]} << (28 - 4 * box);
                for (std::size_t bit = 0; bit < 32; ++bit)
                    if (before >> (32 - kDesP[bit]) & 1) t[box][in] |= 0x80000000u >> bit;
            }
        }
        return t;
    }();
    return tables;
}

// Swap the bits of `a` that `mask` selects `shift` places up with those of `b`.
void exchange(std::uint32_t& a, std::uint32_t& b, int shift, std::uint32_t mask) {
    const std::uint32_t t = ((a >> shift) ^ b) & mask;
    b ^= t;
    a ^= t << shift;
}

}  // namespace

Des::Schedule Des::schedule(ByteView key) {
    const std::uint64_t whole = std::uint64_t{load_be(key.data())} << 32 | load_be(key.data() + 4);
    std::uint32_t c = 0, d = 0;
    for (std::size_t i = 0; i < 28; ++i) {
        c = c << 1 | static_cast<std::uint32_t>(whole >> (64 - kDesPc1[i]) & 1);
        d = d << 1 | static_cast<std::uint32_t>(whole >> (64 - kDesPc1[28 + i]) & 1);
    }
    Schedule out{};
    for (std::size_t round = 0; round < 16; ++round) {
        for (int n = 0; n < kDesShifts[round]; ++n) {
            c = (c << 1 | c >> 27) & 0x0FFFFFFF;
            d = (d << 1 | d >> 27) & 0x0FFFFFFF;
        }
        const std::uint64_t both = std::uint64_t{c} << 28 | d;
        for (std::size_t i = 0; i < 48; ++i) out[round][i / 6] = static_cast<std::uint8_t>(out[round][i / 6] << 1 | (both >> (56 - kDesPc2[i]) & 1));
    }
    return out;
}

void Des::run(const Schedule& keys, bool backwards, std::uint32_t& left, std::uint32_t& right) {
    const DesTables& t = des_tables();
    for (std::size_t round = 0; round < 16; ++round) {
        const std::array<std::uint8_t, 8>& key = keys[backwards ? 15 - round : round];
        std::uint32_t f = 0;
        for (std::size_t i = 0; i < 8; ++i) f ^= t[i][(std::rotl(right, static_cast<int>(4 * i + 5)) & 63) ^ key[i]];
        const std::uint32_t next = left ^ f;
        left = right;
        right = next;
    }
    std::swap(left, right);   // (the last round does not cross over)
}

Des::Des(ByteView key) {
    if (key.size() != 8 && key.size() != 16 && key.size() != 24) throw UsageError("a DES key is 8 bytes, a 3DES key 16 or 24");
    triple_ = key.size() > 8;
    for (std::size_t i = 0; i < key.size() / 8; ++i) keys_[i] = schedule(key.subspan(8 * i, 8));
    if (key.size() == 16) keys_[2] = keys_[0];
}

void Des::block(const std::uint8_t* in, std::uint8_t* out, bool encrypt) const {
    std::uint32_t l = load_be(in), r = load_be(in + 4);
    exchange(l, r, 4, 0x0F0F0F0F);   // the initial permutation
    exchange(l, r, 16, 0x0000FFFF);
    exchange(r, l, 2, 0x33333333);
    exchange(r, l, 8, 0x00FF00FF);
    exchange(l, r, 1, 0x55555555);
    if (!triple_) {
        run(keys_[0], !encrypt, l, r);
    } else {   // encrypt with the first key, decrypt with the second, encrypt with the third; back again the other way round
        run(keys_[encrypt ? 0 : 2], !encrypt, l, r);
        run(keys_[1], encrypt, l, r);
        run(keys_[encrypt ? 2 : 0], !encrypt, l, r);
    }
    exchange(l, r, 1, 0x55555555);   // and its inverse
    exchange(r, l, 8, 0x00FF00FF);
    exchange(r, l, 2, 0x33333333);
    exchange(l, r, 16, 0x0000FFFF);
    exchange(l, r, 4, 0x0F0F0F0F);
    store_be(out, l);
    store_be(out + 4, r);
}

void Des::encrypt(const std::uint8_t* in, std::uint8_t* out) const { block(in, out, true); }
void Des::decrypt(const std::uint8_t* in, std::uint8_t* out) const { block(in, out, false); }

// ---- whole messages --------------------------------------------------------------------------------------------------

namespace {

template <class Block>
Bytes run_all(const Block& cipher, ByteView data, bool encrypt, Bytes* iv) {
    constexpr std::size_t kSize = Block::kBlock;
    if (data.size() % kSize != 0) throw InternalError("a block cipher was given part of a block");
    if (iv != nullptr && iv->size() != kSize) throw InternalError("a chaining value is one block");
    Bytes out(data.size());
    for (std::size_t at = 0; at < data.size(); at += kSize) {
        const std::uint8_t* from = data.data() + at;
        std::uint8_t* to = out.data() + at;
        if (iv == nullptr) {
            if (encrypt) cipher.encrypt(from, to);
            else cipher.decrypt(from, to);
        } else if (encrypt) {
            for (std::size_t i = 0; i < kSize; ++i) (*iv)[i] ^= from[i];
            cipher.encrypt(iv->data(), to);
            std::memcpy(iv->data(), to, kSize);
        } else {
            cipher.decrypt(from, to);
            for (std::size_t i = 0; i < kSize; ++i) to[i] ^= (*iv)[i];
            std::memcpy(iv->data(), from, kSize);
        }
    }
    return out;
}

// What a PKCS#1 v1.5 signature of a SHA-1 digest seals: 00 01 FF..FF 00, the name of SHA-1, the digest. Empty when the key is too small.
Bytes sealed_sha1(ByteView digest, std::size_t size) {
    static constexpr std::uint8_t kSha1[] = {0x30, 0x21, 0x30, 0x09, 0x06, 0x05, 0x2B, 0x0E, 0x03, 0x02, 0x1A, 0x05, 0x00, 0x04, 0x14};
    const std::size_t tail = sizeof kSha1 + digest.size();
    if (digest.size() != 20 || size < tail + 11) return {};
    Bytes out(size, 0xFF);
    out[0] = 0;
    out[1] = 1;
    out[size - tail - 1] = 0;
    std::copy(std::begin(kSha1), std::end(kSha1), out.end() - static_cast<std::ptrdiff_t>(tail));
    std::copy(digest.begin(), digest.end(), out.end() - 20);
    return out;
}

}  // namespace

Bytes run_blocks(const Aes& cipher, ByteView data, bool encrypt, Bytes* iv) { return run_all(cipher, data, encrypt, iv); }
Bytes run_blocks(const Des& cipher, ByteView data, bool encrypt, Bytes* iv) { return run_all(cipher, data, encrypt, iv); }

// ---- AES-GCM ---------------------------------------------------------------------------------------------------------

AesGcm::AesGcm(ByteView key) : cipher_(key), table_(16 * 256) {
    std::array<std::uint8_t, 16> zero{}, h{};
    cipher_.encrypt(zero.data(), h.data());
    // A block is a polynomial over GF(2), its first bit x^0; times x is a shift to the right, x^128 = x^7 + x^2 + x + 1.
    Block power{std::uint64_t{load_be(h.data())} << 32 | load_be(h.data() + 4), std::uint64_t{load_be(h.data() + 8)} << 32 | load_be(h.data() + 12)};
    for (std::size_t place = 0; place < 16; ++place) {
        Block* row = table_.data() + 256 * place;
        for (std::size_t bit = 0x80; bit != 0; bit >>= 1) {
            row[bit] = power;
            const bool out = (power.low & 1) != 0;
            power.low = power.low >> 1 | power.high << 63;
            power.high = power.high >> 1 ^ (out ? 0xE100000000000000u : 0);
        }
        for (std::size_t v = 1; v < 256; ++v) {
            const std::size_t lowest = v & (~v + 1);
            if (lowest != v) row[v] = {row[v ^ lowest].high ^ row[lowest].high, row[v ^ lowest].low ^ row[lowest].low};
        }
    }
}

void AesGcm::hash(Block& state, ByteView data) const {
    for (std::size_t at = 0; at < data.size(); at += 16) {
        std::uint8_t b[16] = {};
        std::memcpy(b, data.data() + at, std::min<std::size_t>(16, data.size() - at));
        store_be(b, load_be(b) ^ static_cast<std::uint32_t>(state.high >> 32));
        store_be(b + 4, load_be(b + 4) ^ static_cast<std::uint32_t>(state.high));
        store_be(b + 8, load_be(b + 8) ^ static_cast<std::uint32_t>(state.low >> 32));
        store_be(b + 12, load_be(b + 12) ^ static_cast<std::uint32_t>(state.low));
        state = {};
        for (std::size_t i = 0; i < 16; ++i) {
            const Block& t = table_[256 * i + b[i]];
            state.high ^= t.high;
            state.low ^= t.low;
        }
    }
}

std::array<std::uint8_t, 16> AesGcm::tag(ByteView nonce, ByteView extra, ByteView ciphertext) const {
    Block state;
    hash(state, extra);
    hash(state, ciphertext);
    std::array<std::uint8_t, 16> sizes{}, out{}, counter{};
    const auto store64 = [](std::uint8_t* p, std::uint64_t v) {
        store_be(p, static_cast<std::uint32_t>(v >> 32));
        store_be(p + 4, static_cast<std::uint32_t>(v));
    };
    store64(sizes.data(), std::uint64_t{extra.size()} * 8);
    store64(sizes.data() + 8, std::uint64_t{ciphertext.size()} * 8);
    hash(state, sizes);
    store64(out.data(), state.high);
    store64(out.data() + 8, state.low);
    std::memcpy(counter.data(), nonce.data(), kNonce);
    counter[15] = 1;
    cipher_.encrypt(counter.data(), counter.data());
    for (std::size_t i = 0; i < 16; ++i) out[i] ^= counter[i];
    return out;
}

void AesGcm::apply_keystream(ByteView nonce, ByteView in, std::uint8_t* out) const {
    std::uint8_t counter[16], stream[16];
    std::memcpy(counter, nonce.data(), kNonce);
    std::uint32_t number = 2;   // (1 is the tag's)
    for (std::size_t at = 0; at < in.size(); at += 16) {
        store_be(counter + 12, number++);
        cipher_.encrypt(counter, stream);
        const std::size_t n = std::min<std::size_t>(16, in.size() - at);
        for (std::size_t i = 0; i < n; ++i) out[at + i] = in[at + i] ^ stream[i];
    }
}

Bytes AesGcm::seal(ByteView nonce, ByteView extra, ByteView data) const {
    if (nonce.size() != kNonce) throw UsageError("an AES-GCM nonce is 12 bytes");
    Bytes out(data.size());
    apply_keystream(nonce, data, out.data());
    const std::array<std::uint8_t, 16> t = tag(nonce, extra, out);
    append(out, t);
    return out;
}

std::optional<Bytes> AesGcm::open(ByteView nonce, ByteView extra, ByteView sealed) const {
    if (nonce.size() != kNonce) throw UsageError("an AES-GCM nonce is 12 bytes");
    if (sealed.size() < kTag) return std::nullopt;
    const ByteView data = sealed.first(sealed.size() - kTag), given = sealed.last(kTag);
    const std::array<std::uint8_t, 16> t = tag(nonce, extra, data);
    std::uint8_t differs = 0;   // (every byte is looked at, wherever the first difference is)
    for (std::size_t i = 0; i < kTag; ++i) differs = static_cast<std::uint8_t>(differs | (t[i] ^ given[i]));
    if (differs != 0) return std::nullopt;
    Bytes out(data.size());
    apply_keystream(nonce, data, out.data());
    return out;
}

// ---- RSA -------------------------------------------------------------------------------------------------------------

RsaNumbers rsa_generate(unsigned bits, RandomSource& random) {
    if (bits < 512 || bits > 16384 || bits % 64 != 0) throw InternalError("an RSA key is 512 to 16384 bits, a multiple of 64");
    const Nat e(65537), one(1);
    const auto prime = [&] {
        for (;;) {
            const Nat p = Nat::random_prime(bits / 2, random);
            if (!((p - one) % e).is_zero()) return p;   // (e is prime: it shares a factor with p - 1 only by dividing it)
        }
    };
    Nat p = prime(), q = prime();
    while (p == q) q = prime();
    if (p < q) std::swap(p, q);
    const std::size_t half = bits / 16;
    RsaNumbers k;
    k.e = e.to_be();
    k.n = (p * q).to_be(bits / 8);
    k.p = p.to_be(half);
    k.q = q.to_be(half);
    k.dp = Nat::inv_mod(e, p - one)->to_be(half);
    k.dq = Nat::inv_mod(e, q - one)->to_be(half);
    k.u = Nat::inv_mod(q, p)->to_be(half);
    return k;
}

std::optional<Bytes> rsa_sign_sha1(ByteView e, ByteView n, ByteView p, ByteView q, ByteView digest) {
    const Nat exponent = Nat::from_be(e), modulus = Nat::from_be(n), first = Nat::from_be(p), second = Nat::from_be(q), one(1);
    if (first <= one || second <= one || first * second != modulus) return std::nullopt;
    const Bytes sealed = sealed_sha1(digest, n.size());
    if (sealed.empty()) return std::nullopt;
    const Nat message = Nat::from_be(sealed);
    if (message >= modulus) return std::nullopt;
    const std::optional<Nat> dp = Nat::inv_mod(exponent, first - one), dq = Nat::inv_mod(exponent, second - one), u = Nat::inv_mod(second, first);
    if (!dp || !dq || !u) return std::nullopt;
    // the two halves, joined (the Chinese remainder theorem): four times faster than one power of the whole size
    const Nat a = Nat::pow_mod(message % first, *dp, first), b = Nat::pow_mod(message % second, *dq, second);
    const Nat signature = b + second * (((a + first - b % first) * *u) % first);
    if (Nat::pow_mod(signature, exponent, modulus) != message) return std::nullopt;   // (p or q was not a prime)
    return signature.to_be(n.size());
}

bool rsa_verify_sha1(ByteView e, ByteView n, ByteView digest, ByteView signature) {
    const Nat exponent = Nat::from_be(e), modulus = Nat::from_be(n), number = Nat::from_be(signature);
    if (signature.size() != n.size() || modulus <= Nat(1) || number >= modulus) return false;
    const Bytes sealed = sealed_sha1(digest, n.size());
    return !sealed.empty() && Nat::pow_mod(number, exponent, modulus) == Nat::from_be(sealed);
}

}  // namespace cb::crypto::own
