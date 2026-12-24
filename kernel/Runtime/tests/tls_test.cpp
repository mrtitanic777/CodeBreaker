// cb-unity: alone (its helpers' names are others' too)
// Tests of CodeBreaker's own TLS and what it stands on: curves, AES-GCM, certificates, and connections to a real server (OpenSSL's, where there is one).
#include "core/tls.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <format>
#include <thread>

#include "core/crypto_own.hpp"
#include "core/env.hpp"
#include "core/fs.hpp"
#include "core/http_exchange.hpp"
#include "core/process.hpp"
#include "core/testing.hpp"
#include "core/text.hpp"

using namespace cb;
using namespace cb::crypto;
using std::chrono::milliseconds;

namespace {

#include "certificates_test.inc"

Bytes from_base64(std::string_view s) {
    static constexpr std::string_view kDigits = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    Bytes out;
    std::uint32_t held = 0;
    int bits = 0;
    for (const char c : s) {
        const std::size_t v = kDigits.find(c);
        if (v == std::string_view::npos) continue;
        held = held << 6 | static_cast<std::uint32_t>(v);
        if ((bits += 6) >= 8) out.push_back(static_cast<std::uint8_t>(held >> (bits -= 8)));
    }
    return out;
}

constexpr std::int64_t kIn2026 = 1782864000;   // 1 July 2026

std::string checked(std::initializer_list<const char*> chain, std::string_view host = "test.example.org", std::int64_t now = kIn2026) {
    static const std::vector<Certificate> roots{read_certificate(from_base64(kRoot)), read_certificate(from_base64(kWeak))};
    std::vector<Bytes> sent;
    for (const char* c : chain) sent.push_back(from_base64(c));
    return check_server(sent, host, now, roots);
}
bool says(const std::string& text, std::string_view part) {
    if (text.find(part) != std::string::npos) return true;
    std::fprintf(stderr, "said: %s\n", text.c_str());
    return false;
}

}  // namespace

CB_TEST("core.tls.sha384_and_its_hmac", [] {
    CB_CHECK_EQ(to_hex(sha384(as_bytes("abc"))), "cb00753f45a35e8bb5a03d699ac65007272c32ab0eded1631a8b605a43ff5bed8086072ba1e7cc2358baeca134c825a7");
    const ByteView data = as_bytes("what do ya want for nothing?");   // RFC 4231, case 2
    CB_CHECK_EQ(to_hex(hmac(Hasher::Algorithm::Sha384, as_bytes("Jefe"), std::span<const ByteView>(&data, 1))),
                "af45d2e376484031617f78d2b58a6b1b9c7ef464f5a01b47e42ec3736322445e8e2240ca5e69e2c78b3239ecfab21649");
});

CB_TEST("core.tls.aes_gcm_published_vectors", [] {
    const Bytes nonce = from_hex("cafebabefacedbaddecaf888"), extra = from_hex("feedfacedeadbeeffeedfacedeadbeefabaddad2");
    const Bytes plain = from_hex("d9313225f88406e5a55909c5aff5269a86a7a9531534f7da2e4c303d8a318a721c3c0c95956809532fcf0e2449a6b525b16aedf5aa0de657ba637b39");
    const own::AesGcm short_key(from_hex("feffe9928665731c6d6a8f9467308308")), long_key(from_hex("feffe9928665731c6d6a8f9467308308feffe9928665731c6d6a8f9467308308"));
    const Bytes sealed = short_key.seal(nonce, extra, plain);
    CB_CHECK_EQ(to_hex(sealed), "42831ec2217774244b7221b784d0d49ce3aa212f2c02a4e035c17e2329aca12e21d514b25466931c7d8f6a5aac84aa051ba30b396a0aac973d58e0915bc94fbc3221a5db94fae95ae7121a47");
    CB_CHECK_EQ(to_hex(long_key.seal(nonce, extra, plain)),
                "522dc1f099567d07f47f37a32a84427d643a8cdcbfe5c0c97598a2bd2555d1aa8cb08e48590dbb3da7b08b1056828838c5f61e6393ba7a0abcc9f66276fc6ece0f4e1768cddf8853bb2d551b");
    CB_CHECK_EQ(to_hex(own::AesGcm(Bytes(16)).seal(Bytes(12), {}, {})), "58e2fccefa7e3061367f1d57a4e7455a");
    CB_CHECK(short_key.open(nonce, extra, sealed) == plain);
    for (const std::size_t at : {std::size_t{0}, sealed.size() / 2, sealed.size() - 1}) {   // a bit changed anywhere: nothing comes out
        Bytes changed = sealed;
        changed[at] ^= 1;
        CB_CHECK(!short_key.open(nonce, extra, changed));
    }
    CB_CHECK(!short_key.open(nonce, plain, sealed));
    CB_CHECK(!short_key.open(nonce, extra, ByteView(sealed).first(15)));
});

CB_TEST("core.tls.curves", [] {
    for (const Curve* c : {&p256(), &p384(), &p521()}) {
        CB_CHECK(on_curve(*c, c->g));
        CB_CHECK(multiply(*c, c->n, c->g).infinity);   // (all of the curve's constants take part in these two)
        CB_CHECK(multiply(*c, c->n + Nat(1), c->g) == c->g);
        const Nat a = Nat::random_below(c->n, os_random()), b = Nat::random_below(c->n, os_random());
        const Point shared = multiply(*c, a, multiply(*c, b, c->g));
        CB_CHECK(shared == multiply(*c, b, multiply(*c, a, c->g)));
        CB_CHECK(shared == multiply(*c, (a * b) % c->n, c->g));
        const Bytes encoded = encode_point(*c, shared);
        CB_CHECK(decode_point(*c, encoded) == shared);
        Bytes off = encoded;
        off.back() ^= 1;
        CB_CHECK(!decode_point(*c, off));
        CB_CHECK(!decode_point(*c, ByteView(encoded).first(encoded.size() - 1)));
    }
    // RFC 6979, A.2.5: "sample" with SHA-256 on P-256
    const Point key{Nat::from_be(from_hex("60fed4ba255a9d31c961eb74c6356d68c049b8923b61fa6ce669622e60f29fb6")),
                    Nat::from_be(from_hex("7903fe1008b8bc99a41ae9e95628bc64f2f1b20c2d7e9f5177a3c294d4462299"))};
    const Nat r = Nat::from_be(from_hex("efd48b2aacb6a8fd1140dd9cd45e81d69d2c877b56aaf991c34d0ea84eaf3716")), s = Nat::from_be(from_hex("f7cb1c942d657c41d436c7a1b6e29f65f3e900dbb9aff4064dc4ab2f843acda8"));
    CB_CHECK(ecdsa_verify(p256(), key, sha256(as_bytes("sample")), r, s));
    CB_CHECK(!ecdsa_verify(p256(), key, sha256(as_bytes("Sample")), r, s));
    CB_CHECK(!ecdsa_verify(p256(), key, sha256(as_bytes("sample")), s, r));
    CB_CHECK(!ecdsa_verify(p256(), key, sha256(as_bytes("sample")), Nat(), s));
});

CB_TEST("core.tls.derive_published_vector", [] {
    CB_CHECK_EQ(to_hex(tls::derive(Hasher::Algorithm::Sha256, from_hex("9bbe436ba940f017b17652849a71db35"), "test label", from_hex("a0ba9f936cda311827a6f796ffd5198c"), 100)),
                "e3f229ba727be17b8d122620557cd453c2aab21d07c3d495329b52d4e61edb5a6b301791e90d35c9c9a46b4e14baf9af0fa022f7077def17abfd3797c0564bab4fbc91666e9def9b97fce34f796789baa4"
                "8082d122ee42c5a72e5a5110fff70187347b66");
});

CB_TEST("core.tls.certificates_that_are_good", [] {
    CB_CHECK_EQ(checked({kLeaf, kMid}), "");
    CB_CHECK_EQ(checked({kLeaf, kDeep, kRoot, kMid}), "");   // any order, one not needed, the root along
    CB_CHECK_EQ(checked({kRsaleaf}), "");
    CB_CHECK_EQ(checked({kLeaf521}), "");
    CB_CHECK_EQ(checked({kLeaf, kMid}, "LOCALHOST"), "");
    CB_CHECK_EQ(checked({kLeaf, kMid}, "127.0.0.1"), "");
    CB_CHECK_EQ(checked({kLeaf, kMid}, "a.wild.example.org"), "");
    CB_CHECK(std::holds_alternative<EcPublicKey>(read_certificate(from_base64(kLeaf521)).key));
});

CB_TEST("core.tls.certificates_that_are_not", [] {
    CB_CHECK(says(checked({kLeaf, kMid}, "example.org"), "is for test.example.org"));
    CB_CHECK(says(checked({kLeaf, kMid}, "wild.example.org"), "not wild.example.org"));
    CB_CHECK(says(checked({kLeaf, kMid}, "a.b.wild.example.org"), "not a.b.wild"));   // a star is one name
    CB_CHECK(says(checked({kLeaf, kMid}, "ignored.example.org"), "not ignored"));    // the common name is not looked at
    CB_CHECK(says(checked({kLeaf, kMid}, "127.0.0.2"), "not 127.0.0.2"));
    CB_CHECK(says(checked({}), "no certificate"));
    CB_CHECK(says(checked({kLeaf}), "no authority"));   // what is between is missing
    CB_CHECK(says(checked({kOld, kMid}), "valid from 2020-01-01 to 2021-01-01, and this computer's clock says 2026-07-01"));
    CB_CHECK(says(checked({kLeaf, kMid}, "localhost", 1735689600), "clock says 2025-01-01"));   // too early
    CB_CHECK(says(checked({kSha1leaf}), "signature"));
    CB_CHECK(says(checked({kWeakleaf}), "signature"));   // an authority's key of 1024 bits
    CB_CHECK(says(checked({kNotca, kLeaf, kMid}), "may not issue certificates"));
    CB_CHECK(says(checked({kDeepleaf, kDeep, kMid}), "for other authorities"));
    CB_CHECK(says(checked({kClient}), "not for a server"));
    CB_CHECK(says(checked({kStrange}), "does not understand"));
    CB_CHECK(says(checked({kForged}), "signature"));             // the root's name is not the root
    CB_CHECK(says(checked({kForged, kStranger}), "signature"));   // nor when its own certificate says so
});

CB_TEST("core.tls.a_certificate_with_any_bit_changed_is_not_good", [] {
    const Bytes good = from_base64(kLeaf), mid = from_base64(kMid);
    const std::vector<Certificate> roots{read_certificate(from_base64(kRoot))};
    for (std::size_t at = 0; at < good.size(); at += 3) {   // (and none may crash the reader)
        Bytes changed = good;
        changed[at] ^= static_cast<std::uint8_t>(1u << (at % 8));
        const std::vector<Bytes> chain{changed, mid};
        CB_CHECK(!check_server(chain, "test.example.org", kIn2026, roots).empty());
        CB_CHECK_THROWS_AS(FormatError, read_certificate(ByteView(good).first(at)));
    }
});

CB_TEST("core.tls.the_trusted_authorities_can_be_read", [] {
    CB_CHECK(trusted_roots().size() >= 100);
    std::size_t usable = 0;
    for (const Certificate& c : trusted_roots()) usable += c.authority && c.not_understood.empty() && !std::holds_alternative<std::monostate>(c.key) ? 1u : 0u;
    CB_CHECK(usable >= trusted_roots().size() - 3);
});

// ---- connections to OpenSSL's test server ----------------------------------------------------------------------------

namespace {

struct Server {
    fs::ScopedTempDir dir{"cb_tls"};
    std::vector<Certificate> roots;
    std::uint16_t port = 0;
    std::optional<process::Process> child;

    // A server with a fresh certificate of its own for localhost, that hands out the files of its folder.
    Server(const std::vector<std::string>& key, std::vector<std::string> options) {
        const auto openssl = fs::which("openssl");
        if (!openssl) throw testing::Skipped("needs openssl");
        process::ProcessSpec make;
        make.cwd = dir.path();
        make.argv = {fs::to_text(*openssl), "req", "-x509", "-nodes", "-keyout", "k.pem", "-out", "c.pem", "-days", "2", "-subj", "/CN=here", "-addext", "subjectAltName=DNS:localhost"};
        make.argv.insert(make.argv.end(), key.begin(), key.end());
        process::run_checked(make);
        const std::string pem = fs::read_text(dir.path() / "c.pem");
        const std::size_t from = pem.find("-----\n") == std::string::npos ? pem.find("-----\r\n") : pem.find("-----\n");
        roots.push_back(read_certificate(from_base64(std::string_view(pem).substr(from + 5, pem.find("-----END") - from - 5))));
        port = net::Listener::listen("127.0.0.1", 0)->port();   // (free a moment ago)
        process::ProcessSpec serve;
        serve.cwd = dir.path();
        serve.argv = {fs::to_text(*openssl), "s_server", "-accept", std::format("127.0.0.1:{}", port), "-key", "k.pem", "-cert", "c.pem", "-WWW", "-quiet"};
        serve.argv.insert(serve.argv.end(), options.begin(), options.end());
        serve.out = serve.err = process::Capture::Discard;
        child.emplace(process::start(serve));
        for (int i = 0; i < 100 && !net::connect("127.0.0.1", port, milliseconds(200)); ++i) std::this_thread::sleep_for(milliseconds(50));
    }
};

std::string fetch(std::uint16_t port, const std::vector<Certificate>& roots, std::string_view file, std::string_view host = "localhost") {
    std::string why;
    auto socket = net::connect_to_host("127.0.0.1", port, milliseconds(5000), &why);
    if (!socket) throw InternalError(why);
    socket->set_receive_timeout(milliseconds(20000));
    tls::Client client(*socket, host, {&roots, std::nullopt});
    client.send(as_bytes(std::format("GET /{} HTTP/1.0\r\n\r\n", file)));
    std::string got;
    for (Bytes part = client.receive(); !part.empty(); part = client.receive()) got.append(as_text(part));
    return got;
}

std::string failure(const auto& work) {
    try {
        work();
    } catch (const tls::TlsError& e) {
        return e.what();
    }
    return "no failure";
}

const std::vector<std::string> kEc{"-newkey", "ec", "-pkeyopt", "ec_paramgen_curve:P-256"};

}  // namespace

CB_TEST("core.tls.talks_to_openssl", [] {
    struct Case {
        std::vector<std::string> key;
        const char *cipher, *group;
    };
    const Case cases[] = {
        {{"-newkey", "rsa:2048"}, "ECDHE-RSA-AES128-GCM-SHA256", "P-256"},
        {{"-newkey", "rsa:3072"}, "ECDHE-RSA-AES256-GCM-SHA384", "P-384"},
        {kEc, "ECDHE-ECDSA-AES128-GCM-SHA256", "P-521"},
        {{"-newkey", "ec", "-pkeyopt", "ec_paramgen_curve:P-384"}, "ECDHE-ECDSA-AES256-GCM-SHA384", "P-256"},
        {{"-newkey", "ec", "-pkeyopt", "ec_paramgen_curve:P-521"}, "ECDHE-ECDSA-AES256-GCM-SHA384", "P-384"},
    };
    Bytes big(1500000);
    for (std::size_t i = 0; i < big.size(); ++i) big[i] = static_cast<std::uint8_t>('a' + (i * 7 + (i >> 9)) % 26);   // (letters: on Windows OpenSSL reads the file as text)
    for (const Case& c : cases) {
        const Server server(c.key, {"-tls1_2", "-cipher", c.cipher, "-groups", c.group});
        fs::write_file(server.dir.path() / "big.bin", big);
        const std::string got = fetch(server.port, server.roots, "big.bin");
        const std::size_t body = got.find("\r\n\r\n");
        CB_CHECK(body != std::string::npos && got.size() - body - 4 == big.size() && std::equal(big.begin(), big.end(), as_bytes(got).begin() + static_cast<std::ptrdiff_t>(body + 4)));
    }
});

CB_TEST("core.tls.refuses_a_server_it_should_not_trust", [] {
    const Server server(kEc, {"-tls1_2"});
    CB_CHECK(says(failure([&] { fetch(server.port, server.roots, "c.pem", "example.org"); }), "not example.org"));
    CB_CHECK(says(failure([&] { fetch(server.port, trusted_roots(), "c.pem"); }), "no authority"));
    CB_CHECK(fetch(server.port, server.roots, "c.pem").find("BEGIN CERTIFICATE") != std::string::npos);   // (the server is all right)
    // the key of another: the certificate alone is no proof
    const Server other(kEc, {"-tls1_2"});
    CB_CHECK(says(failure([&] { fetch(other.port, server.roots, "c.pem"); }), "cannot be trusted"));
});

CB_TEST("core.tls.a_server_without_tls_1_2_is_said_so", [] {
    const Server server(kEc, {"-tls1_3"});
    CB_CHECK(says(failure([&] { fetch(server.port, server.roots, "c.pem"); }), "does not speak TLS 1.2"));
});

CB_TEST("core.tls.a_byte_changed_on_the_way_is_noticed", [] {
    const Server server(kEc, {"-tls1_2"});
    fs::write_file(server.dir.path() / "some.bin", Bytes(20000));
    // someone in between, who changes the server's byte number `at` (or cuts the connection there)
    const auto through = [&](std::size_t at, bool cut) {
        auto listener = net::Listener::listen("127.0.0.1", 0);
        const std::uint16_t port = listener->port();
        std::thread between([&] {
            auto client = listener->accept(milliseconds(5000));
            auto up = net::connect("127.0.0.1", server.port);
            if (!client || !up) return;
            client->set_receive_timeout(milliseconds(20));
            up->set_receive_timeout(milliseconds(20));
            Bytes buffer(4096);
            std::size_t seen = 0;
            for (;;) {
                std::int64_t n = client->receive(buffer);
                if (n == 0 || (n < 0 && !client->timed_out())) return;
                if (n > 0 && !up->send(ByteView(buffer).first(static_cast<std::size_t>(n)))) return;
                n = up->receive(buffer);
                if (n == 0 || (n < 0 && !up->timed_out())) return;
                if (n < 0) continue;
                const auto size = static_cast<std::size_t>(n);
                if (at >= seen && at < seen + size) {
                    if (cut) {
                        client->send(ByteView(buffer).first(at - seen));
                        return;
                    }
                    buffer[at - seen] ^= 0x10;
                }
                seen += size;
                if (!client->send(ByteView(buffer).first(size))) return;
            }
        });
        const std::string said = failure([&] { fetch(port, server.roots, "some.bin"); });
        between.join();
        return said;
    };
    CB_CHECK(says(through(5000, false), "changed on its way"));                  // in the data
    CB_CHECK(says(through(20, false), "does not have the key of its certificate"));   // in the server's random number: the signature covers it
    CB_CHECK(says(through(5000, true), "broke off"));
    CB_CHECK_EQ(through(1u << 30, false), "no failure");
});

#ifdef _WIN32
CB_TEST("core.http.own_follows_redirects_and_reads_chunks", [] {
    auto listener = net::Listener::listen("127.0.0.1", 0);
    const std::string base = std::format("http://127.0.0.1:{}", listener->port());
    std::thread server([&] {
        while (auto client = listener->accept(milliseconds(3000))) {
            Bytes in(4096);
            const std::int64_t n = client->receive(in);
            const std::string request(as_text(ByteView(in).first(static_cast<std::size_t>(std::max<std::int64_t>(n, 0)))));
            if (request.starts_with("GET /a?x=1 ")) client->send("HTTP/1.1 302 Found\r\nLocation: b\r\n\r\n");
            else if (request.starts_with("GET /b ")) client->send("HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n5\r\nhello\r\n7;x\r\n, world\r\n0\r\n\r\n");
            else if (request.starts_with("GET /short ")) client->send("HTTP/1.1 200 OK\r\nContent-Length: 10\r\n\r\nhello");
            else if (request.starts_with("GET /cut ")) client->send("HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\nFFFFFFFFFFFFFFF0\r\nhello");
            else if (request.starts_with("GET /loop ")) client->send("HTTP/1.1 301 Moved\r\nLocation: /loop\r\n\r\n");
            else if (request.starts_with("GET /end ")) return;
            else client->send("HTTP/1.1 404 Not Found\r\n\r\n");
        }
    });
    CB_CHECK_EQ(std::string(as_text(http::own::get(base + "/a?x=1", {}))), "hello, world");
    CB_CHECK_THROWS_AS(http::HttpError, http::own::get(base + "/short", {}));
    CB_CHECK_THROWS_AS(http::HttpError, http::own::get(base + "/cut", {}));
    CB_CHECK_THROWS_AS(http::HttpError, http::own::get(base + "/loop", {}));
    CB_CHECK_THROWS_AS(http::HttpError, http::own::get(base + "/none", {}));
    CB_CHECK_THROWS_AS(http::HttpError, http::own::get(base + "/end", {}));
    server.join();
});

CB_TEST("core.http.own_downloads_from_the_web", [] {
    const std::string sites = testing::opt_in("CB_TLS_SITES", "https addresses, separated by spaces");
    for (const std::string_view url : text::split_ws(sites)) {
        const auto start = std::chrono::steady_clock::now();
        std::string said;
        try {
            said = std::format("{} bytes", http::own::get(url, {}).size());
        } catch (const std::exception& e) {
            said = e.what();
        }
        std::fprintf(stderr, "%s\n", std::format("{:6.2f} s  {}: {}", std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count(), url, said).c_str());
    }
});
#endif
