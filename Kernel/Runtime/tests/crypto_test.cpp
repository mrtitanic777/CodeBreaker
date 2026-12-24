#include "core/crypto.hpp"
#include "core/crypto_own.hpp"

#include "core/error.hpp"
#include "core/testing.hpp"

using namespace cb;
using namespace cb::crypto;

CB_TEST("core.crypto.known_digests", [] {
    const ByteView abc = as_bytes("abc");
    CB_CHECK_EQ(to_hex(md5(abc)), "900150983cd24fb0d6963f7d28e17f72");
    CB_CHECK_EQ(to_hex(sha1(abc)), "a9993e364706816aba3e25717850c26c9cd0d89d");
    CB_CHECK_EQ(to_hex(sha256(abc)), "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    CB_CHECK_EQ(to_hex(sha512(abc)).substr(0, 32), "ddaf35a193617abacc417349ae204131");
    CB_CHECK_EQ(to_hex(md5(ByteView{})), "d41d8cd98f00b204e9800998ecf8427e");   // the empty input
    CB_CHECK_EQ(to_hex(sha256(ByteView{})), "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
});

CB_TEST("core.crypto.streaming_equals_one_shot", [] {
    Bytes big(300000);
    for (std::size_t i = 0; i < big.size(); ++i) big[i] = static_cast<std::uint8_t>(i * 31 + 7);
    Hasher h(Hasher::Algorithm::Sha256);
    h.update(ByteView(big).first(1000));
    h.update(ByteView(big).subspan(1000, 99999));
    h.update(ByteView(big).subspan(100999));
    Bytes streamed = h.finish();
    Sha256Digest whole = sha256(big);
    CB_CHECK(equal_bytes(streamed, whole));
    CB_CHECK_THROWS_AS(InternalError, h.finish());   // a finished hasher cannot finish again
    CB_CHECK_THROWS_AS(InternalError, h.update(as_bytes("x")));
});

CB_TEST("core.crypto.hex", [] {
    CB_CHECK_EQ(to_hex(Bytes{0x00, 0xAB, 0xFF}), "00abff");
    CB_CHECK(from_hex("00abFF") == (Bytes{0x00, 0xAB, 0xFF}));
    CB_CHECK_EQ(from_hex("").size(), 0u);
    CB_CHECK_THROWS_AS(FormatError, from_hex("abc"));    // odd length
    CB_CHECK_THROWS_AS(FormatError, from_hex("zz"));     // not hex
});

CB_TEST("core.crypto.crc32_adler32", [] {
    CB_CHECK_EQ(crc32(as_bytes("123456789")), 0xCBF43926u);
    CB_CHECK_EQ(crc32(ByteView{}), 0u);
    // continuing over a second block gives the whole-input value
    const ByteView text = as_bytes("hello, world");
    CB_CHECK_EQ(crc32(text.subspan(5), crc32(text.first(5))), crc32(text));
    CB_CHECK_EQ(adler32(as_bytes("Wikipedia")), 0x11E60398u);
    CB_CHECK_EQ(adler32(ByteView{}), 1u);
    CB_CHECK_EQ(adler32(text.subspan(5), adler32(text.first(5))), adler32(text));
});

CB_TEST("core.crypto.hmac_sha1_rfc2202", [] {
    const auto mac = [](ByteView key, std::string_view data) { return to_hex(hmac_sha1(key, as_bytes(data))); };
    CB_CHECK_EQ(mac(Bytes(20, 0x0b), "Hi There"), "b617318655057264e28bc0b6fb378c8ef146be00");                 // test case 1
    CB_CHECK_EQ(mac(as_bytes("Jefe"), "what do ya want for nothing?"), "effcdf6ae5eb2fa2d27416d5f184df9c259a7c79");   // 2
    CB_CHECK_EQ(mac(Bytes(80, 0xaa), "Test Using Larger Than Block-Size Key - Hash Key First"),
                "aa4ae5e15272d00e95705637ce8a3b55ed402112");                                                    // 6: a key over one block
    // the message may come in parts; MD5 is the same construction (RFC 2202 case 2)
    const ByteView halves[] = {as_bytes("what do ya "), as_bytes("want for nothing?")};
    CB_CHECK_EQ(to_hex(hmac(Hasher::Algorithm::Sha1, as_bytes("Jefe"), halves)), "effcdf6ae5eb2fa2d27416d5f184df9c259a7c79");
    CB_CHECK_EQ(to_hex(hmac(Hasher::Algorithm::Md5, as_bytes("Jefe"), std::span<const ByteView>(halves))),
                "750c783e6ab0b503eaa86e310a5db738");
});

CB_TEST("core.crypto.rc4_known_answers", [] {
    CB_CHECK_EQ(to_hex(rc4(as_bytes("Key"), as_bytes("Plaintext"))), "bbf316e8d940af0ad3");
    CB_CHECK_EQ(to_hex(rc4(as_bytes("Wiki"), as_bytes("pedia"))), "1021bf0420");
    CB_CHECK_EQ(to_hex(rc4(as_bytes("Secret"), as_bytes("Attack at dawn"))), "45a01f645fc35b383552544b9bf5");
    // one stream continues across calls, and applying it twice from a fresh start gives the input back
    Rc4 in_pieces(as_bytes("Secret"));
    Bytes data = to_bytes("Attack at dawn");
    in_pieces.apply(ByteSpan(data).first(6));
    in_pieces.apply(ByteSpan(data).subspan(6));
    CB_CHECK_EQ(to_hex(data), "45a01f645fc35b383552544b9bf5");
    CB_CHECK(Rc4(as_bytes("Secret")).process(data) == to_bytes("Attack at dawn"));
    CB_CHECK_THROWS_AS(UsageError, (void)Rc4(ByteView{}));
    CB_CHECK_THROWS_AS(UsageError, (void)Rc4(Bytes(257, 1)));
});

// ---- CodeBreaker's own ciphers and RSA (crypto_own.hpp), which Windows XP uses ----------------------------------------------------------

namespace {

Bytes counted(std::size_t size, unsigned step) {
    Bytes out(size);
    for (std::size_t i = 0; i < size; ++i) out[i] = static_cast<std::uint8_t>(i * step + (i >> 5) + 11);
    return out;
}

// One block there and back.
template <class Block>
void known_block(const char* key, const char* plain, const char* sealed) {
    const Block cipher(from_hex(key));
    const Bytes in = from_hex(plain);
    const Bytes out = own::run_blocks(cipher, in, true, nullptr);
    CB_CHECK_EQ(to_hex(out), sealed);
    CB_CHECK_EQ(to_hex(own::run_blocks(cipher, out, false, nullptr)), plain);
}

}  // namespace

CB_TEST("core.crypto.own_known_answers", [] {
    // FIPS 197, appendix C
    known_block<own::Aes>("000102030405060708090a0b0c0d0e0f", "00112233445566778899aabbccddeeff", "69c4e0d86a7b0430d8cdb78070b4c55a");
    known_block<own::Aes>("000102030405060708090a0b0c0d0e0f1011121314151617", "00112233445566778899aabbccddeeff", "dda97ca4864cdfe06eaf70a0ec0d7191");
    known_block<own::Aes>("000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f", "00112233445566778899aabbccddeeff", "8ea2b7ca516745bfeafc49904b496089");
    known_block<own::Des>("133457799bbcdff1", "0123456789abcdef", "85e813540f0ab405");
    // NIST SP 800-67, B.1
    known_block<own::Des>("0123456789abcdef23456789abcdef01456789abcdef0123", "5468652071756663", "a826fd8ce53b855f");
    CB_CHECK_THROWS_AS(UsageError, own::Aes(Bytes(15)));
    CB_CHECK_THROWS_AS(UsageError, own::Des(Bytes(9)));
});

// The same bytes as the system's own, over many blocks and a chaining value carried from call to call.
CB_TEST("core.crypto.own_ciphers_are_the_systems", [] {
    using Kind = Cipher::Algorithm;
    const struct {
        Kind kind;
        std::size_t key, block;
    } kinds[] = {{Kind::Aes, 16, 16}, {Kind::Aes, 32, 16}, {Kind::Des, 8, 8}, {Kind::Des2, 16, 8}, {Kind::Des3, 24, 8}};
    for (const auto& k : kinds) {
        for (unsigned round = 1; round <= 20; ++round) {
            const Bytes key = counted(k.key, 2 * round + 7), data = counted(48 * 40, 6 * round + 1);
            for (const bool cbc : {false, true}) {
                Cipher system(k.kind, key, cbc);
                const auto run = [&](ByteView in, bool encrypt, Bytes& iv) {
                    Bytes* chain = cbc ? &iv : nullptr;
                    return k.kind == Kind::Aes ? own::run_blocks(own::Aes(key), in, encrypt, chain) : own::run_blocks(own::Des(key), in, encrypt, chain);
                };
                for (const bool encrypt : {true, false}) {
                    Bytes iv = counted(k.block, 3), own_iv = iv;
                    for (const ByteView part : {ByteView(data).first(48), ByteView(data).subspan(48)}) CB_CHECK(equal_bytes(system.run(part, encrypt, iv), run(part, encrypt, own_iv)));
                    if (cbc) CB_CHECK(equal_bytes(iv, own_iv));
                }
            }
        }
    }
});

CB_TEST("core.crypto.own_rsa_and_the_systems_agree", [] {
    const Bytes digest = counted(20, 13);
    Bytes other = digest;
    other[7] ^= 1;
    for (const unsigned bits : {1024u, 2048u}) {
        for (const RsaNumbers& k : {rsa_generate(bits), own::rsa_generate(bits)}) {   // each one's key, signed by both
            CB_CHECK_EQ(k.n.size(), std::size_t{bits / 8});
            CB_CHECK_EQ(k.dp.size(), std::size_t{bits / 16});
            const Nat p = Nat::from_be(k.p), q = Nat::from_be(k.q), e = Nat::from_be(k.e), one(1);
            CB_CHECK(p * q == Nat::from_be(k.n));
            CB_CHECK((Nat::from_be(k.dp) * e) % (p - one) == one);
            CB_CHECK((Nat::from_be(k.dq) * e) % (q - one) == one);
            CB_CHECK((Nat::from_be(k.u) * q) % p == one);
            const std::optional<Bytes> theirs = rsa_sign_sha1(k.e, k.n, k.p, k.q, digest), ours = own::rsa_sign_sha1(k.e, k.n, k.p, k.q, digest);
            CB_CHECK(theirs && ours);
            if (!theirs || !ours) return;
            CB_CHECK(equal_bytes(*theirs, *ours));   // (PKCS#1 v1.5 has one signature per message)
            CB_CHECK(rsa_verify_sha1(k.e, k.n, digest, *ours));
            CB_CHECK(own::rsa_verify_sha1(k.e, k.n, digest, *theirs));
            CB_CHECK(!own::rsa_verify_sha1(k.e, k.n, other, *ours));
            Bytes broken = *ours;
            broken[3] ^= 1;
            CB_CHECK(!own::rsa_verify_sha1(k.e, k.n, digest, broken));
        }
    }
    const RsaNumbers k = own::rsa_generate(1024);
    CB_CHECK(!own::rsa_sign_sha1(k.e, k.n, k.p, k.p, digest));   // not this key's primes
});
