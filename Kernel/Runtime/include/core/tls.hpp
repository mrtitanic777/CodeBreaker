// core/tls.hpp -- the client's end of a TLS 1.2 connection (RFC 5246), written here for a Windows whose own is too old for today's servers:
// XP's stops at TLS 1.0, and those up to 8.1 lack the ciphers most servers ask for. http.hpp chooses; callers download with that.
//
//     std::optional<net::Socket> socket = net::connect_to_host("example.org", 443, ...);
//     tls::Client tls(*socket, "example.org");       // the handshake; TlsError if the server is not the host it says, or on any other failure
//     tls.send(as_bytes("GET / HTTP/1.1\r\n..."));
//     for (Bytes part = tls.receive(); !part.empty(); part = tls.receive()) ...
//
// It speaks the part of TLS that every current server has: an ephemeral elliptic-curve key exchange (P-256, P-384, P-521) signed with RSA or
// ECDSA, and AES-GCM. The server's certificate is always checked (certificate.hpp). Not offered: TLS 1.3 and what is older than 1.2,
// session resumption, renegotiation, a certificate of the client's own.
#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "core/bytes.hpp"
#include "core/certificate.hpp"
#include "core/error.hpp"
#include "core/socket.hpp"

namespace cb::tls {

class TlsError : public Error {
public:
    explicit TlsError(const std::string& what) : Error(what) {}
    CB_ERROR_BOILERPLATE(TlsError)
};

struct Trust {
    const std::vector<crypto::Certificate>* roots = nullptr;   // nullptr: crypto::trusted_roots()
    std::optional<std::int64_t> now;                           // seconds since 1970; unset: the computer's clock
};

class Client {
public:
    // Does the handshake on a connected socket, which must outlive the client and whose timeouts are the caller's.
    Client(net::Socket& socket, std::string_view host, const Trust& trust = {});
    Client(const Client&) = delete;
    Client& operator=(const Client&) = delete;
    ~Client();

    void send(ByteView data);
    // The next part of what the server sent; empty when it has ended.
    Bytes receive();
    // Whether the end was the server's word (and not a connection that broke, or was cut by someone in between).
    bool ended_properly() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

// The pseudorandom function of TLS 1.2 (RFC 5246, section 5): `size` bytes from a secret, a label and a seed. (For the tests as well.)
Bytes derive(crypto::Hasher::Algorithm algorithm, ByteView secret, std::string_view label, ByteView seed, std::size_t size);

}  // namespace cb::tls
