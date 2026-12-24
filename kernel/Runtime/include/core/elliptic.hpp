// core/elliptic.hpp -- the elliptic curves of the web's certificates and key exchange: NIST P-256, P-384 and P-521 (FIPS 186-4).
//
//     const Curve& c = p256();
//     auto key = decode_point(c, spki_bytes);                       // nullopt: not a point of the curve
//     bool good = ecdsa_verify(c, *key, sha256(message), r, s);
//     Point ours = multiply(c, secret, c.g);                        // half of a Diffie-Hellman exchange
//
// On the numbers of natural.hpp, and like them not constant-time: a secret here is one connection's, made and thrown away with it.
// CodeBreaker's TLS (tls.hpp) uses it, where the system has none that today's servers accept.
#pragma once

#include <cstddef>
#include <optional>

#include "core/bytes.hpp"
#include "core/natural.hpp"

namespace cb::crypto {

struct Point {
    Nat x, y;
    bool infinity = false;
    friend bool operator==(const Point&, const Point&) = default;
};

// y^2 = x^3 - 3x + b modulo p; g generates the group of n points.
struct Curve {
    std::size_t bytes = 0;   // of a coordinate
    Nat p, b, n;
    Point g;
};

const Curve& p256();
const Curve& p384();
const Curve& p521();

bool on_curve(const Curve& curve, const Point& point);
Point multiply(const Curve& curve, const Nat& k, const Point& point);

// A point as bytes: 4, x, y (SEC 1's uncompressed form, the only one taken). Decoding checks that it is on the curve.
Bytes encode_point(const Curve& curve, const Point& point);
std::optional<Point> decode_point(const Curve& curve, ByteView bytes);

// Whether (r, s) is the ECDSA signature of `digest` by the owner of `key`.
bool ecdsa_verify(const Curve& curve, const Point& key, ByteView digest, const Nat& r, const Nat& s);

}  // namespace cb::crypto
