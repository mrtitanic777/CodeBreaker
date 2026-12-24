// cb-unity: alone
#include "core/elliptic.hpp"

#include <algorithm>
#include <string_view>

#include "core/crypto.hpp"
#include "core/error.hpp"

namespace cb::crypto {

namespace {

Nat number(std::string_view hex) { return Nat::from_be(from_hex(hex)); }

// A point as (X / Z^2, Y / Z^3), which adds without a division; Z = 0 is infinity.
struct Jacobian {
    Nat x, y, z;
};

// Arithmetic modulo the curve's prime.
class Field {
public:
    explicit Field(const Nat& p) : p_(p) {}
    Nat add(const Nat& a, const Nat& b) const {
        Nat s = a + b;
        return s >= p_ ? s - p_ : s;
    }
    Nat sub(const Nat& a, const Nat& b) const { return a >= b ? a - b : a + p_ - b; }
    Nat mul(const Nat& a, const Nat& b) const { return (a * b) % p_; }
    Nat square(const Nat& a) const { return mul(a, a); }

private:
    const Nat& p_;
};

Jacobian twice(const Field& f, const Jacobian& a) {
    if (a.z.is_zero() || a.y.is_zero()) return {};
    const Nat delta = f.square(a.z), gamma = f.square(a.y), beta = f.mul(a.x, gamma);
    const Nat t = f.mul(f.sub(a.x, delta), f.add(a.x, delta));   // (the curve's -3)
    const Nat alpha = f.add(f.add(t, t), t);
    const Nat beta2 = f.add(beta, beta), beta4 = f.add(beta2, beta2);
    Jacobian r;
    r.x = f.sub(f.square(alpha), f.add(beta4, beta4));
    r.z = f.sub(f.sub(f.square(f.add(a.y, a.z)), gamma), delta);
    const Nat square = f.square(gamma), square2 = f.add(square, square), square4 = f.add(square2, square2);
    r.y = f.sub(f.mul(alpha, f.sub(beta4, r.x)), f.add(square4, square4));
    return r;
}

Jacobian add(const Field& f, const Jacobian& a, const Jacobian& b) {
    if (a.z.is_zero()) return b;
    if (b.z.is_zero()) return a;
    const Nat az2 = f.square(a.z), bz2 = f.square(b.z);
    const Nat u1 = f.mul(a.x, bz2), u2 = f.mul(b.x, az2);
    const Nat s1 = f.mul(a.y, f.mul(b.z, bz2)), s2 = f.mul(b.y, f.mul(a.z, az2));
    const Nat h = f.sub(u2, u1), r = f.sub(s2, s1);
    if (h.is_zero()) return r.is_zero() ? twice(f, a) : Jacobian{};
    const Nat h2 = f.square(h), h3 = f.mul(h, h2), v = f.mul(u1, h2);
    Jacobian out;
    out.x = f.sub(f.sub(f.square(r), h3), f.add(v, v));
    out.y = f.sub(f.mul(r, f.sub(v, out.x)), f.mul(s1, h3));
    out.z = f.mul(f.mul(a.z, b.z), h);
    return out;
}

Jacobian lift(const Point& p) { return p.infinity ? Jacobian{} : Jacobian{p.x, p.y, Nat(1)}; }

Point lower(const Curve& c, const Field& f, const Jacobian& a) {
    Point out;
    if (a.z.is_zero()) {
        out.infinity = true;
        return out;
    }
    const std::optional<Nat> inverse = Nat::inv_mod(a.z, c.p);
    CB_ASSERT(inverse.has_value(), "a curve's prime is not prime");
    const Nat i2 = f.square(*inverse);
    out.x = f.mul(a.x, i2);
    out.y = f.mul(a.y, f.mul(i2, *inverse));
    return out;
}

}  // namespace

const Curve& p256() {
    static const Curve c{32,
                         number("ffffffff00000001000000000000000000000000ffffffffffffffffffffffff"),
                         number("5ac635d8aa3a93e7b3ebbd55769886bc651d06b0cc53b0f63bce3c3e27d2604b"),
                         number("ffffffff00000000ffffffffffffffffbce6faada7179e84f3b9cac2fc632551"),
                         {number("6b17d1f2e12c4247f8bce6e563a440f277037d812deb33a0f4a13945d898c296"),
                          number("4fe342e2fe1a7f9b8ee7eb4a7c0f9e162bce33576b315ececbb6406837bf51f5")}};
    return c;
}

const Curve& p384() {
    static const Curve c{48,
                         number("fffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffeffffffff0000000000000000ffffffff"),
                         number("b3312fa7e23ee7e4988e056be3f82d19181d9c6efe8141120314088f5013875ac656398d8a2ed19d2a85c8edd3ec2aef"),
                         number("ffffffffffffffffffffffffffffffffffffffffffffffffc7634d81f4372ddf581a0db248b0a77aecec196accc52973"),
                         {number("aa87ca22be8b05378eb1c71ef320ad746e1d3b628ba79b9859f741e082542a385502f25dbf55296c3a545e3872760ab7"),
                          number("3617de4a96262c6f5d9e98bf9292dc29f8f41dbd289a147ce9da3113b5f0b8c00a60b1ce1d7e819d7a431d7c90ea0e5f")}};
    return c;
}

const Curve& p521() {
    static const Curve c{
        66,
        Nat(1).shifted_left(521) - Nat(1),
        number("0051953eb9618e1c9a1f929a21a0b68540eea2da725b99b315f3b8b489918ef109e156193951ec7e937b1652c0bd3bb1bf073573df883d2c34f1ef451fd46b503f00"),
        number("01fffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffa51868783bf2f966b7fcc0148f709a5d03bb5c9b8899c47aebb6fb71e91386409"),
        {number("00c6858e06b70404e9cd9e3ecb662395b4429c648139053fb521f828af606b4d3dbaa14b5e77efe75928fe1dc127a2ffa8de3348b3c1856a429bf97e7e31c2e5bd66"),
         number("011839296a789a3bc0045c8a5fb42c7d1bd998f54449579b446817afbd17273e662c97ee72995ef42640c550b9013fad0761353c7086a272c24088be94769fd16650")}};
    return c;
}

bool on_curve(const Curve& c, const Point& a) {
    if (a.infinity) return true;
    if (a.x >= c.p || a.y >= c.p) return false;
    const Field f(c.p);
    const Nat x3 = f.mul(f.square(a.x), a.x), x_times_3 = f.add(f.add(a.x, a.x), a.x);
    return f.square(a.y) == f.add(f.sub(x3, x_times_3), c.b);
}

Point multiply(const Curve& c, const Nat& k, const Point& point) {
    const Field f(c.p);
    const Jacobian base = lift(point);
    Jacobian r;
    for (std::size_t i = k.bit_length(); i-- > 0;) {
        r = twice(f, r);
        if (k.bit(i)) r = add(f, r, base);
    }
    return lower(c, f, r);
}

Bytes encode_point(const Curve& c, const Point& a) {
    if (a.infinity) throw UsageError("the point at infinity has no coordinates");
    Bytes out{4};
    append(out, a.x.to_be(c.bytes));
    append(out, a.y.to_be(c.bytes));
    return out;
}

std::optional<Point> decode_point(const Curve& c, ByteView bytes) {
    if (bytes.size() != 1 + 2 * c.bytes || bytes[0] != 4) return std::nullopt;
    Point p{Nat::from_be(bytes.subspan(1, c.bytes)), Nat::from_be(bytes.subspan(1 + c.bytes)), false};
    if (!on_curve(c, p)) return std::nullopt;
    return p;   // (these curves have no other points than g's multiples: no further check is needed)
}

bool ecdsa_verify(const Curve& c, const Point& key, ByteView digest, const Nat& r, const Nat& s) {
    if (r.is_zero() || s.is_zero() || r >= c.n || s >= c.n || key.infinity || !on_curve(c, key)) return false;
    Nat e = Nat::from_be(digest);
    if (const std::size_t bits = c.n.bit_length(); digest.size() * 8 > bits) e = e.shifted_right(digest.size() * 8 - bits);
    const std::optional<Nat> w = Nat::inv_mod(s, c.n);
    if (!w) return false;
    const Nat u1 = (e * *w) % c.n, u2 = (r * *w) % c.n;
    // u1 * g + u2 * key, both in one pass over the bits
    const Field f(c.p);
    const Jacobian g = lift(c.g), q = lift(key), both = add(f, g, q);
    Jacobian sum;
    for (std::size_t i = std::max(u1.bit_length(), u2.bit_length()); i-- > 0;) {
        sum = twice(f, sum);
        const bool one = u1.bit(i), two = u2.bit(i);
        if (one || two) sum = add(f, sum, one && two ? both : one ? g : q);
    }
    const Point at = lower(c, f, sum);
    return !at.infinity && at.x % c.n == r;
}

}  // namespace cb::crypto
