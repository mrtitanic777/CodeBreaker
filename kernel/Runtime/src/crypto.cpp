#include "core/crypto.hpp"

#include <algorithm>
#include <array>
#include <cstring>
#include <format>

#include "core/error.hpp"

namespace cb::crypto {

namespace {

template <class Digest>
Digest digest_of(Hasher::Algorithm a, ByteView data) {
    Hasher h(a);
    h.update(data);
    Bytes d = h.finish();
    Digest out{};
    CB_ASSERT(d.size() == out.size(), "digest size");
    std::copy(d.begin(), d.end(), out.begin());
    return out;
}

}  // namespace

Md5Digest md5(ByteView data) { return digest_of<Md5Digest>(Hasher::Algorithm::Md5, data); }
Sha1Digest sha1(ByteView data) { return digest_of<Sha1Digest>(Hasher::Algorithm::Sha1, data); }
Sha256Digest sha256(ByteView data) { return digest_of<Sha256Digest>(Hasher::Algorithm::Sha256, data); }
Sha384Digest sha384(ByteView data) { return digest_of<Sha384Digest>(Hasher::Algorithm::Sha384, data); }
Sha512Digest sha512(ByteView data) { return digest_of<Sha512Digest>(Hasher::Algorithm::Sha512, data); }

// ---- hex ----------------------------------------------------------------------------------------------

std::string to_hex(ByteView data) {
    static constexpr char kDigits[] = "0123456789abcdef";
    std::string out;
    out.reserve(data.size() * 2);
    for (std::uint8_t b : data) {
        out.push_back(kDigits[b >> 4]);
        out.push_back(kDigits[b & 15]);
    }
    return out;
}

Bytes from_hex(std::string_view hex) {
    if (hex.size() % 2 != 0) throw FormatError("hex", hex.size(), "odd number of hex digits");
    auto nibble = [&](std::size_t at) -> std::uint8_t {
        const char c = hex[at];
        if (c >= '0' && c <= '9') return static_cast<std::uint8_t>(c - '0');
        if (c >= 'a' && c <= 'f') return static_cast<std::uint8_t>(c - 'a' + 10);
        if (c >= 'A' && c <= 'F') return static_cast<std::uint8_t>(c - 'A' + 10);
        throw FormatError("hex", at, "not a hex digit");
    };
    Bytes out(hex.size() / 2);
    for (std::size_t i = 0; i < out.size(); ++i) out[i] = static_cast<std::uint8_t>((nibble(2 * i) << 4) | nibble(2 * i + 1));
    return out;
}

// ---- CRC-32 and Adler-32 ------------------------------------------------------------------------------

namespace {

const std::array<std::uint32_t, 256>& crc_table() {
    static const std::array<std::uint32_t, 256> table = [] {
        std::array<std::uint32_t, 256> t{};
        for (std::uint32_t i = 0; i < 256; ++i) {
            std::uint32_t c = i;
            for (int k = 0; k < 8; ++k) c = (c & 1) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
            t[i] = c;
        }
        return t;
    }();
    return table;
}

}  // namespace

std::uint32_t crc32(ByteView data, std::uint32_t seed) {
    const auto& table = crc_table();
    std::uint32_t c = seed ^ 0xFFFFFFFFu;
    for (std::uint8_t b : data) c = table[(c ^ b) & 0xFF] ^ (c >> 8);
    return c ^ 0xFFFFFFFFu;
}

std::uint32_t adler32(ByteView data, std::uint32_t seed) {
    constexpr std::uint32_t kMod = 65521;
    std::uint32_t a = seed & 0xFFFF, b = seed >> 16;
    for (std::uint8_t byte : data) {
        a = (a + byte) % kMod;
        b = (b + a) % kMod;
    }
    return (b << 16) | a;
}

Bytes hmac(Hasher::Algorithm algorithm, ByteView key, std::span<const ByteView> parts) {
    const std::size_t block = algorithm == Hasher::Algorithm::Sha384 || algorithm == Hasher::Algorithm::Sha512 ? 128 : 64;
    Bytes k(key.begin(), key.end());
    if (k.size() > block) {
        Hasher h(algorithm);
        h.update(key);
        k = h.finish();
    }
    k.resize(block, 0);
    Bytes inner(block), outer(block);
    for (std::size_t i = 0; i < block; ++i) {
        inner[i] = k[i] ^ 0x36;
        outer[i] = k[i] ^ 0x5C;
    }
    Hasher in(algorithm);
    in.update(inner);
    for (ByteView p : parts) in.update(p);
    const Bytes digest = in.finish();
    Hasher out(algorithm);
    out.update(outer);
    out.update(digest);
    return out.finish();
}

Sha1Digest hmac_sha1(ByteView key, ByteView data) {
    const Bytes d = hmac(Hasher::Algorithm::Sha1, key, std::span<const ByteView>(&data, 1));
    Sha1Digest out{};
    CB_ASSERT(d.size() == out.size(), "digest size");
    std::copy(d.begin(), d.end(), out.begin());
    return out;
}

Rc4::Rc4(ByteView key) {
    if (key.empty() || key.size() > 256) throw UsageError(std::format("an RC4 key is 1 to 256 bytes, not {}", key.size()));
    for (std::size_t i = 0; i < 256; ++i) s_[i] = static_cast<std::uint8_t>(i);
    std::uint8_t j = 0;
    for (std::size_t i = 0; i < 256; ++i) {
        j = static_cast<std::uint8_t>(j + s_[i] + key[i % key.size()]);
        std::swap(s_[i], s_[j]);
    }
}

void Rc4::apply(ByteSpan data) {
    std::uint8_t s[256];   // the state in locals: the compiler keeps i, j and the table in registers and cache
    std::memcpy(s, s_.data(), 256);
    std::uint8_t i = i_, j = j_;
    for (std::uint8_t& byte : data) {
        i = static_cast<std::uint8_t>(i + 1);
        const std::uint8_t si = s[i];
        j = static_cast<std::uint8_t>(j + si);
        const std::uint8_t sj = s[j];
        s[i] = sj;
        s[j] = si;
        byte ^= s[static_cast<std::uint8_t>(si + sj)];
    }
    std::memcpy(s_.data(), s, 256);
    i_ = i;
    j_ = j;
}

Bytes Rc4::process(ByteView data) {
    Bytes out(data.begin(), data.end());
    apply(out);
    return out;
}

Bytes rc4(ByteView key, ByteView data) { return Rc4(key).process(data); }

}  // namespace cb::crypto
