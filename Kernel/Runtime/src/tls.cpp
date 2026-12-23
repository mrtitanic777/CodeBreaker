// cb-unity: alone
#include "core/tls.hpp"

#include <algorithm>
#include <array>
#include <ctime>
#include <format>
#include <utility>

#include "core/crypto_own.hpp"
#include "core/elliptic.hpp"

namespace cb::tls {

using crypto::Curve;
using crypto::Hasher;
using crypto::Nat;
using crypto::SignatureKind;

namespace {

// The kinds of record and of handshake message, and the extensions, by their numbers.
constexpr std::uint8_t kChangeCipher = 20, kAlert = 21, kHandshake = 22, kData = 23;
constexpr std::uint8_t kHelloRequest = 0, kClientHello = 1, kServerHello = 2, kCertificate = 11, kServerKeyExchange = 12, kCertificateRequest = 13, kServerHelloDone = 14,
                       kClientKeyExchange = 16, kFinished = 20;
constexpr std::uint16_t kServerName = 0, kGroups = 10, kPointFormats = 11, kSignatures = 13, kProtocols = 16, kExtendedMaster = 23, kRenegotiation = 0xFF01;
constexpr std::uint16_t kVersion = 0x0303;   // TLS 1.2
constexpr std::size_t kMostPlain = 1 << 14;
constexpr std::size_t kMostHandshake = 1 << 18;   // (a chain of certificates is a few thousand bytes)
constexpr std::size_t kRandom = 32, kMaster = 48, kFinishedSize = 12;

// The alerts this side sends.
constexpr std::uint8_t kCloseNotify = 0, kUnexpectedMessage = 10, kBadRecord = 20, kHandshakeFailure = 40, kBadCertificate = 42, kIllegalParameter = 47, kDecodeError = 50,
                       kDecryptError = 51, kProtocolVersion = 70, kNoRenegotiation = 100;

struct Suite {
    std::uint16_t number;
    SignatureKind::Key signed_with;
    std::size_t key;   // bytes
    Hasher::Algorithm hash;
};
constexpr std::array kSuites{
    Suite{0xC02B, SignatureKind::Key::Ecdsa, 16, Hasher::Algorithm::Sha256},   // TLS_ECDHE_ECDSA_WITH_AES_128_GCM_SHA256
    Suite{0xC02F, SignatureKind::Key::Rsa, 16, Hasher::Algorithm::Sha256},     // TLS_ECDHE_RSA_WITH_AES_128_GCM_SHA256
    Suite{0xC02C, SignatureKind::Key::Ecdsa, 32, Hasher::Algorithm::Sha384},   // TLS_ECDHE_ECDSA_WITH_AES_256_GCM_SHA384
    Suite{0xC030, SignatureKind::Key::Rsa, 32, Hasher::Algorithm::Sha384},     // TLS_ECDHE_RSA_WITH_AES_256_GCM_SHA384
};

struct Group {
    std::uint16_t number;
    const Curve& (*curve)();
};
constexpr std::array kCurves{Group{23, &crypto::p256}, Group{24, &crypto::p384}, Group{25, &crypto::p521}};

struct Scheme {
    std::uint16_t number;
    SignatureKind kind;
};
constexpr std::array kSchemes{
    Scheme{0x0403, {SignatureKind::Key::Ecdsa, Hasher::Algorithm::Sha256}}, Scheme{0x0503, {SignatureKind::Key::Ecdsa, Hasher::Algorithm::Sha384}},
    Scheme{0x0603, {SignatureKind::Key::Ecdsa, Hasher::Algorithm::Sha512}}, Scheme{0x0401, {SignatureKind::Key::Rsa, Hasher::Algorithm::Sha256}},
    Scheme{0x0501, {SignatureKind::Key::Rsa, Hasher::Algorithm::Sha384}},   Scheme{0x0601, {SignatureKind::Key::Rsa, Hasher::Algorithm::Sha512}},
};

const char* alert_text(std::uint8_t number) {
    switch (number) {
        case 40: return "it found no way of speaking that both sides know";
        case 42: case 43: case 44: case 45: case 46: case 48: return "it refused a certificate";
        case 70: return "it does not speak TLS 1.2";
        case 80: return "it had an error of its own";
        case 112: return "it does not know that name";
        default: return "it ended the connection";
    }
}

// ---- writing and reading the messages: numbers with their high byte first, and lists with their size before them ------

class Writer {
public:
    void u8(std::size_t v) { out.push_back(static_cast<std::uint8_t>(v)); }
    void u16(std::size_t v) {
        u8(v >> 8);
        u8(v);
    }
    void bytes(ByteView v) { append(out, v); }
    // What `body` writes, with its size in `width` bytes before it.
    template <class F>
    void sized(std::size_t width, F&& body) {
        const std::size_t at = out.size();
        out.resize(at + width);
        body();
        std::size_t size = out.size() - at - width;
        for (std::size_t i = width; i-- > 0; size >>= 8) out[at + i] = static_cast<std::uint8_t>(size);
    }
    Bytes out;
};

struct Failure {
    std::uint8_t alert;
    std::string what;
};
[[noreturn]] void fail(std::uint8_t alert, std::string what) { throw Failure{alert, std::move(what)}; }

class Reader {
public:
    explicit Reader(ByteView data) : data_(data) {}
    bool done() const { return data_.empty(); }
    ByteView bytes(std::size_t n) {
        if (data_.size() < n) fail(kDecodeError, "a message of the server's ends early");
        const ByteView v = data_.first(n);
        data_ = data_.subspan(n);
        return v;
    }
    std::size_t number(std::size_t width) {
        std::size_t v = 0;
        for (const std::uint8_t b : bytes(width)) v = v << 8 | b;
        return v;
    }
    std::uint8_t u8() { return bytes(1)[0]; }
    std::uint16_t u16() { return static_cast<std::uint16_t>(number(2)); }
    ByteView sized(std::size_t width) { return bytes(number(width)); }
    void end() const {
        if (!done()) fail(kDecodeError, "a message of the server's is longer than it says");
    }

private:
    ByteView data_;
};

// One direction's sealing: the key, the part of the nonce that stays, and the number of the next record.
struct Sealing {
    crypto::own::AesGcm cipher;
    Bytes salt;
    std::uint64_t record = 0;

    std::array<std::uint8_t, 13> extra(std::uint8_t kind, std::size_t size) const {
        std::array<std::uint8_t, 13> e{};
        for (std::size_t i = 0; i < 8; ++i) e[i] = static_cast<std::uint8_t>(record >> (56 - 8 * i));
        e[8] = kind;
        e[9] = kVersion >> 8;
        e[10] = kVersion & 0xFF;
        e[11] = static_cast<std::uint8_t>(size >> 8);
        e[12] = static_cast<std::uint8_t>(size);
        return e;
    }
};

struct Message {
    std::uint8_t kind = 0;
    Bytes body;
};

}  // namespace

Bytes derive(Hasher::Algorithm algorithm, ByteView secret, std::string_view label, ByteView seed, std::size_t size) {
    const ByteView name = as_bytes(label);
    const std::array<ByteView, 2> first{name, seed};
    Bytes a = crypto::hmac(algorithm, secret, first), out;
    while (out.size() < size) {
        const std::array<ByteView, 3> parts{ByteView(a), name, seed};
        append(out, crypto::hmac(algorithm, secret, parts));
        const ByteView again(a);
        a = crypto::hmac(algorithm, secret, std::span<const ByteView>(&again, 1));
    }
    out.resize(size);
    return out;
}

struct Client::Impl {
    net::Socket& socket;
    std::optional<Sealing> sealing_out, sealing_in;
    Bytes raw;               // from the socket, not yet looked at
    std::size_t raw_at = 0;
    Bytes handshake_in;      // handshake bytes of the records so far, not yet a whole message
    Bytes transcript;        // every handshake message of both sides, for the Finished ones
    bool ended = false, properly = false;

    explicit Impl(net::Socket& s) : socket(s) {}

    // ---- records --------------------------------------------------------------------------------------------------

    void send_record(std::uint8_t kind, ByteView data) {
        Bytes body(data.begin(), data.end());
        if (sealing_out) {
            Bytes nonce = sealing_out->salt, counter(8);
            for (std::size_t i = 0; i < 8; ++i) counter[i] = static_cast<std::uint8_t>(sealing_out->record >> (56 - 8 * i));
            append(nonce, counter);
            body = counter;
            append(body, sealing_out->cipher.seal(nonce, sealing_out->extra(kind, data.size()), data));
            ++sealing_out->record;
        }
        Writer w;
        w.u8(kind);
        w.u16(kVersion);
        w.sized(2, [&] { w.bytes(body); });
        if (!socket.send(ByteView(w.out))) fail(kCloseNotify, socket.timed_out() ? "sending took too long" : "the connection broke off");
    }

    // `n` more bytes from the server into `raw`; false when it has closed the connection (before the first of them).
    bool fill(std::size_t n) {
        if (raw_at > 0) {
            raw.erase(raw.begin(), raw.begin() + static_cast<std::ptrdiff_t>(raw_at));
            raw_at = 0;
        }
        while (raw.size() < n) {
            const std::size_t had = raw.size();
            raw.resize(had + 32768);
            const std::int64_t got = socket.receive(ByteSpan(raw).subspan(had));
            raw.resize(had + static_cast<std::size_t>(std::max<std::int64_t>(got, 0)));
            if (got < 0) fail(kCloseNotify, socket.timed_out() ? "the server took too long to answer" : "the connection broke off");
            if (got == 0) {
                if (had == 0) return false;
                fail(kDecodeError, "the connection broke off in the middle of a record");
            }
        }
        return true;
    }

    // The next record that is not an alert to pass over, opened; nullopt at the end of the connection.
    std::optional<Message> next_record() {
        for (int empty = 0; empty < 64; ++empty) {
            if (ended) return std::nullopt;
            if (raw.size() - raw_at < 5 && !fill(5)) {
                ended = true;
                return std::nullopt;
            }
            const std::uint8_t kind = raw[raw_at];
            const std::size_t version = std::size_t{raw[raw_at + 1]} << 8 | raw[raw_at + 2], size = std::size_t{raw[raw_at + 3]} << 8 | raw[raw_at + 4];
            if (kind < kChangeCipher || kind > kData || (version >> 8) != 3) fail(kProtocolVersion, "what answers does not speak TLS");
            if (size > kMostPlain + 2048) fail(kIllegalParameter, "a record of the server's is too long");
            if (raw.size() - raw_at < 5 + size) fill(5 + size);
            const ByteView body = ByteView(raw).subspan(raw_at + 5, size);
            Message m{kind, {}};
            if (sealing_in) {
                if (size < 8 + crypto::own::AesGcm::kTag) fail(kBadRecord, "a record of the server's is too short");
                Bytes nonce = sealing_in->salt;
                append(nonce, body.first(8));
                std::optional<Bytes> data = sealing_in->cipher.open(nonce, sealing_in->extra(kind, size - 8 - crypto::own::AesGcm::kTag), body.subspan(8));
                if (!data) fail(kBadRecord, "a record was changed on its way");
                ++sealing_in->record;
                m.body = std::move(*data);
            } else {
                m.body.assign(body.begin(), body.end());
            }
            raw_at += 5 + size;
            if (m.body.size() > kMostPlain) fail(kIllegalParameter, "a record of the server's is too long");
            if (kind == kAlert) {
                if (m.body.size() != 2) fail(kDecodeError, "an alert of the server's cannot be read");
                if (m.body[1] == kCloseNotify) {
                    ended = properly = true;
                    return std::nullopt;
                }
                if (m.body[0] == 1) continue;   // a warning
                ended = true;
                throw TlsError(std::format("the server refused the connection: {} (alert {})", alert_text(m.body[1]), m.body[1]));
            }
            if (m.body.empty()) continue;   // (allowed, and used against old attacks; not without end)
            return m;
        }
        fail(kUnexpectedMessage, "the server sends nothing but empty records");
    }

    // ---- handshake messages ---------------------------------------------------------------------------------------

    void send_handshake(std::uint8_t kind, ByteView body) {
        Writer w;
        w.u8(kind);
        w.sized(3, [&] { w.bytes(body); });
        append(transcript, w.out);
        send_record(kHandshake, w.out);
    }

    Message next_handshake() {
        for (;;) {
            if (handshake_in.size() >= 4) {
                const std::size_t size = std::size_t{handshake_in[1]} << 16 | std::size_t{handshake_in[2]} << 8 | handshake_in[3];
                if (size > kMostHandshake) fail(kIllegalParameter, "a message of the server's is too long");
                if (handshake_in.size() >= 4 + size) {
                    const auto end = handshake_in.begin() + static_cast<std::ptrdiff_t>(4 + size);
                    Message m{handshake_in[0], Bytes(handshake_in.begin() + 4, end)};
                    if (m.kind != kHelloRequest) transcript.insert(transcript.end(), handshake_in.begin(), end);
                    handshake_in.erase(handshake_in.begin(), end);
                    if (m.kind == kHelloRequest) continue;   // (it asks for what is being done)
                    return m;
                }
            }
            std::optional<Message> record = next_record();
            if (!record) throw TlsError("the server closed the connection during the handshake");
            if (record->kind != kHandshake) fail(kUnexpectedMessage, "the server sent something else than a handshake");
            append(handshake_in, record->body);
        }
    }
    Message expect_handshake(std::uint8_t kind) {
        Message m = next_handshake();
        if (m.kind != kind) fail(kUnexpectedMessage, std::format("the server sent message {}, not {}", m.kind, kind));
        return m;
    }

    Bytes transcript_hash(Hasher::Algorithm algorithm) const {
        Hasher h(algorithm);
        h.update(transcript);
        return h.finish();
    }

    // ---- the handshake --------------------------------------------------------------------------------------------

    Bytes client_hello(ByteView random, std::string_view host) const {
        Writer w;
        w.u16(kVersion);
        w.bytes(random);
        w.u8(0);   // no session to go on with
        w.sized(2, [&] {
            for (const Suite& s : kSuites) w.u16(s.number);
        });
        w.sized(1, [&] { w.u8(0); });   // no compression
        w.sized(2, [&] {
            const auto extension = [&w](std::uint16_t number, auto&& body) {
                w.u16(number);
                w.sized(2, body);
            };
            if (host.find_first_not_of("0123456789.") != std::string_view::npos)   // (an address is not a name)
                extension(kServerName, [&] {
                    w.sized(2, [&] {
                        w.u8(0);
                        w.sized(2, [&] { w.bytes(as_bytes(host)); });
                    });
                });
            extension(kGroups, [&] {
                w.sized(2, [&] {
                    for (const Group& g : kCurves) w.u16(g.number);
                });
            });
            extension(kPointFormats, [&] { w.sized(1, [&] { w.u8(0); }); });
            extension(kSignatures, [&] {
                w.sized(2, [&] {
                    for (const Scheme& s : kSchemes) w.u16(s.number);
                });
            });
            extension(kProtocols, [&] {
                w.sized(2, [&] { w.sized(1, [&] { w.bytes(as_bytes("http/1.1")); }); });
            });
            extension(kExtendedMaster, [] {});
            extension(kRenegotiation, [&] { w.u8(0); });
        });
        return std::move(w.out);
    }

    struct Hello {
        const Suite* suite = nullptr;
        Bytes random;
        bool extended_master = false;
    };
    static Hello read_server_hello(const Message& m) {
        Reader r(m.body);
        Hello h;
        if (r.u16() != kVersion) fail(kProtocolVersion, "the server does not speak TLS 1.2");
        const ByteView random = r.bytes(kRandom);
        h.random.assign(random.begin(), random.end());
        r.sized(1);   // its session
        const std::uint16_t number = r.u16();
        for (const Suite& s : kSuites)
            if (s.number == number) h.suite = &s;
        if (h.suite == nullptr) fail(kIllegalParameter, "the server chose a cipher that was not offered");
        if (r.u8() != 0) fail(kIllegalParameter, "the server chose a compression that was not offered");
        if (r.done()) return h;
        Reader extensions(r.sized(2));
        r.end();
        while (!extensions.done()) {
            const std::uint16_t kind = extensions.u16();
            Reader body(extensions.sized(2));
            switch (kind) {
                case kExtendedMaster: h.extended_master = true; break;
                case kRenegotiation:
                    if (!body.sized(1).empty()) fail(kHandshakeFailure, "the server goes on with another connection");
                    break;
                case kServerName: case kGroups: case kPointFormats: case kProtocols: break;
                default: fail(110, "the server answered an extension that was not sent");
            }
        }
        return h;
    }

    static std::vector<Bytes> read_chain(const Message& m) {
        Reader r(m.body);
        Reader list(r.sized(3));
        r.end();
        std::vector<Bytes> chain;
        while (!list.done()) {
            const ByteView der = list.sized(3);
            chain.emplace_back(der.begin(), der.end());
        }
        return chain;
    }

    // The server's half of the key exchange, its signature checked.
    static std::pair<const Curve*, crypto::Point> read_key_exchange(const Message& m, const Suite& suite, const crypto::Certificate& certificate, ByteView client_random,
                                                                    ByteView server_random) {
        Reader r(m.body);
        if (r.u8() != 3) fail(kIllegalParameter, "the server chose a curve that was not offered");
        const std::uint16_t group = r.u16();
        const Curve* curve = nullptr;
        for (const Group& g : kCurves)
            if (g.number == group) curve = &g.curve();
        if (curve == nullptr) fail(kIllegalParameter, "the server chose a curve that was not offered");
        const ByteView encoded = r.sized(1);
        const std::size_t signed_size = 4 + encoded.size();
        const std::uint16_t scheme = r.u16();
        const ByteView signature = r.sized(2);
        r.end();

        const auto known = std::find_if(kSchemes.begin(), kSchemes.end(), [&](const Scheme& s) { return s.number == scheme; });
        if (known == kSchemes.end() || known->kind.key != suite.signed_with) fail(kIllegalParameter, "the server signed in a way that was not offered");
        Bytes message(client_random.begin(), client_random.end());
        append(message, server_random);
        append(message, ByteView(m.body).first(signed_size));
        if (!certificate.may_sign) fail(kBadCertificate, "the server's certificate is not for signing");
        if (!crypto::verify_signature(certificate.key, known->kind, message, signature)) fail(kDecryptError, "the server does not have the key of its certificate");
        const std::optional<crypto::Point> point = crypto::decode_point(*curve, encoded);
        if (!point) fail(kIllegalParameter, "the server's half of the key is not on the curve");
        return {curve, *point};
    }

    void handshake(std::string_view host, const Trust& trust) {
        const Bytes client_random = crypto::os_random().bytes(kRandom);
        send_handshake(kClientHello, client_hello(client_random, host));
        const Hello hello = read_server_hello(expect_handshake(kServerHello));
        const Suite& suite = *hello.suite;

        const std::vector<Bytes> chain = read_chain(expect_handshake(kCertificate));
        const std::int64_t now = trust.now ? *trust.now : static_cast<std::int64_t>(std::time(nullptr));
        if (const std::string wrong = crypto::check_server(chain, host, now, trust.roots != nullptr ? *trust.roots : crypto::trusted_roots()); !wrong.empty())
            fail(kBadCertificate, "the server cannot be trusted: " + wrong);
        const crypto::Certificate certificate = crypto::read_certificate(chain[0]);
        const auto [curve, theirs] = read_key_exchange(expect_handshake(kServerKeyExchange), suite, certificate, client_random, hello.random);

        Message m = next_handshake();
        const bool asked = m.kind == kCertificateRequest;
        if (asked) m = next_handshake();
        if (m.kind != kServerHelloDone || !m.body.empty()) fail(kUnexpectedMessage, "the server's part of the handshake does not end as it should");
        if (!handshake_in.empty()) fail(kUnexpectedMessage, "the server sent more than its part of the handshake");
        if (asked) send_handshake(kCertificate, Bytes{0, 0, 0});   // (there is none to give)

        const Nat ours = Nat::random_below(curve->n - Nat(1), crypto::os_random()) + Nat(1);
        Writer key;
        key.sized(1, [&] { key.bytes(crypto::encode_point(*curve, crypto::multiply(*curve, ours, curve->g))); });
        send_handshake(kClientKeyExchange, key.out);
        const crypto::Point shared = crypto::multiply(*curve, ours, theirs);
        if (shared.infinity) fail(kIllegalParameter, "the server's half of the key gives none");
        const Bytes secret = shared.x.to_be(curve->bytes);

        Bytes randoms = client_random;
        append(randoms, hello.random);
        const Bytes master = hello.extended_master ? derive(suite.hash, secret, "extended master secret", transcript_hash(suite.hash), kMaster)
                                                   : derive(suite.hash, secret, "master secret", randoms, kMaster);
        randoms = hello.random;   // (the keys take them the other way round)
        append(randoms, client_random);
        const Bytes keys = derive(suite.hash, master, "key expansion", randoms, 2 * suite.key + 2 * 4);
        const ByteView k(keys);
        const auto sealing = [&](std::size_t side) {
            const ByteView salt = k.subspan(2 * suite.key + 4 * side, 4);
            return Sealing{crypto::own::AesGcm(k.subspan(suite.key * side, suite.key)), Bytes(salt.begin(), salt.end())};
        };

        send_record(kChangeCipher, Bytes{1});
        sealing_out.emplace(sealing(0));
        send_handshake(kFinished, derive(suite.hash, master, "client finished", transcript_hash(suite.hash), kFinishedSize));

        const std::optional<Message> change = next_record();
        if (!change) throw TlsError("the server closed the connection during the handshake");
        if (change->kind != kChangeCipher || !equal_bytes(change->body, Bytes{1})) fail(kUnexpectedMessage, "the server did not go over to the keys");
        sealing_in.emplace(sealing(1));
        const Bytes wanted = derive(suite.hash, master, "server finished", transcript_hash(suite.hash), kFinishedSize);
        const Message finished = expect_handshake(kFinished);
        if (!equal_bytes(finished.body, wanted)) fail(kDecryptError, "the handshake was changed on its way");
        if (!handshake_in.empty()) fail(kUnexpectedMessage, "the server sent more than its part of the handshake");
        transcript.clear();
    }

    // `work`, with a failure told to the server and thrown as TlsError.
    template <class F>
    auto guarded(F&& work) {
        try {
            return work();
        } catch (const Failure& f) {
            tell(f.alert);
            ended = true;
            throw TlsError(f.what);
        }
    }
    void tell(std::uint8_t alert) {
        if (ended) return;
        try {
            send_record(kAlert, Bytes{static_cast<std::uint8_t>(alert == kCloseNotify ? 1 : 2), alert});
        } catch (const Failure&) {   // (the server is gone: there is no one to tell)
        }
    }
};

Client::Client(net::Socket& socket, std::string_view host, const Trust& trust) : impl_(std::make_unique<Impl>(socket)) {
    impl_->guarded([&] { impl_->handshake(host, trust); });
}

Client::~Client() { impl_->tell(kCloseNotify); }

void Client::send(ByteView data) {
    impl_->guarded([&] {
        while (!data.empty()) {
            const std::size_t n = std::min(data.size(), kMostPlain);
            impl_->send_record(kData, data.first(n));
            data = data.subspan(n);
        }
    });
}

Bytes Client::receive() {
    return impl_->guarded([&]() -> Bytes {
        for (int others = 0; others < 16; ++others) {
            std::optional<Message> m = impl_->next_record();
            if (!m) return {};
            if (m->kind == kData) return std::move(m->body);
            if (m->kind != kHandshake) fail(kUnexpectedMessage, "the server sent something else than data");
            impl_->send_record(kAlert, Bytes{1, kNoRenegotiation});   // (it asks to begin again: no)
        }
        fail(kUnexpectedMessage, "the server keeps asking to begin again");
    });
}

bool Client::ended_properly() const { return impl_->properly; }

}  // namespace cb::tls
