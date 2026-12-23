// core/certificate.hpp -- X.509 certificates (RFC 5280) as a TLS client needs them: read one, and decide whether a server's chain is to be
// trusted for a host.
//
//     std::vector<Bytes> sent = ...;                                          // the server's certificates, its own first
//     const std::string wrong = check_server(sent, "github.com", std::time(nullptr));
//     if (!wrong.empty()) ...                                                  // "the certificate is for *.example.org, not github.com"
//
// What is checked: the names, the dates, each signature up to an authority of trusted_roots(), and what each certificate says it may be
// used for. What is not: whether one was revoked (a Windows download does not check that either). What is not understood is refused:
// a critical extension that is not known here, name constraints, SHA-1 and MD5 signatures, RSA keys under 2048 bits.
#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "core/bytes.hpp"
#include "core/crypto.hpp"
#include "core/elliptic.hpp"
#include "core/natural.hpp"

namespace cb::crypto {

struct RsaPublicKey {
    Nat n, e;
};
struct EcPublicKey {
    const Curve* curve = nullptr;
    Point point;
};
using PublicKey = std::variant<std::monostate, RsaPublicKey, EcPublicKey>;   // (monostate: a kind not known here)

// How a signature was made: RSA is PKCS #1 v1.5.
struct SignatureKind {
    enum class Key { Unknown, Rsa, Ecdsa } key = Key::Unknown;
    Hasher::Algorithm hash = Hasher::Algorithm::Sha256;
    friend bool operator==(const SignatureKind&, const SignatureKind&) = default;
};

// Whether `signature` is that of `message` by the owner of `key`; false for a kind or a key that is not known or not strong enough.
bool verify_signature(const PublicKey& key, SignatureKind kind, ByteView message, ByteView signature);

struct Certificate {
    Bytes signed_part;   // what the signature is of
    Bytes issuer, subject;   // the names, as encoded: an issuer is found by equal bytes
    std::string subject_text;   // the subject's common name (or organization), for messages
    std::int64_t not_before = 0, not_after = 0;   // seconds since 1970
    PublicKey key;
    SignatureKind signature_kind;
    Bytes signature;

    bool authority = false;   // may sign certificates (basic constraints, and the key usage if it is given)
    std::optional<std::uint64_t> path_length;   // how many authorities may stand between it and a server
    bool for_servers = true;   // the extended key usage, if it is given, allows a server
    bool may_sign = true;      // the key usage, if it is given, allows signatures (what a key exchange is signed with)
    std::vector<std::string> dns_names;   // lower case
    std::vector<Bytes> addresses;
    std::string not_understood;   // a critical extension not known here
};

// Throws FormatError if the bytes are not a certificate.
Certificate read_certificate(ByteView der);

// The authorities CodeBreaker trusts: Mozilla's list (trusted_roots.inc says which), read at the first call.
const std::vector<Certificate>& trusted_roots();

// Whether one of the certificate's names is the host's ("*.example.org" covers one name in place of the star). An IPv4 address is looked for
// among its addresses.
bool names_host(const Certificate& certificate, std::string_view host);

// Why the chain must not be trusted for `host` at the time `now`; empty when it can be. `chain` is as a server sends it: its own certificate
// first, then others in any order.
std::string check_server(std::span<const Bytes> chain, std::string_view host, std::int64_t now, const std::vector<Certificate>& roots = trusted_roots());

}  // namespace cb::crypto
