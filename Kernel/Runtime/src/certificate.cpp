// cb-unity: alone
#include "core/certificate.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <format>

#include "core/error.hpp"
#include "core/text.hpp"

namespace cb::crypto {

namespace {

// ---- DER: a tag, a length, that many bytes -----------------------------------------------------------------------------

constexpr std::uint8_t kBoolean = 0x01, kInteger = 0x02, kBitString = 0x03, kOctetString = 0x04, kOid = 0x06, kUtcTime = 0x17, kGeneralizedTime = 0x18,
                       kSequence = 0x30, kSet = 0x31;

struct Item {
    std::uint8_t tag = 0;
    ByteView whole;   // with the tag and the length
    ByteView body;
};

[[noreturn]] void malformed(const char* what) { throw FormatError("certificate", 0, what); }

class Der {
public:
    explicit Der(ByteView data) : data_(data) {}
    bool done() const { return data_.empty(); }
    std::uint8_t tag() const { return data_.empty() ? 0 : data_[0]; }

    Item next() {
        if (data_.size() < 2) malformed("it ends early");
        Item item;
        item.tag = data_[0];
        if ((item.tag & 0x1F) == 0x1F) malformed("a long tag");
        std::size_t head = 2, size = data_[1];
        if (size >= 0x80) {
            const std::size_t count = size & 0x7F;
            if (count == 0 || count > 4 || data_.size() < 2 + count) malformed("a length");
            size = 0;
            for (std::size_t i = 0; i < count; ++i) size = size << 8 | data_[2 + i];
            if (size < 0x80 || data_[2] == 0) malformed("a length that is not the shortest");
            head += count;
        }
        if (data_.size() - head < size) malformed("it ends early");
        item.whole = data_.first(head + size);
        item.body = item.whole.subspan(head);
        data_ = data_.subspan(head + size);
        return item;
    }
    Item expect(std::uint8_t wanted, const char* what) {
        if (tag() != wanted) malformed(what);
        return next();
    }
    void end(const char* what) const {
        if (!done()) malformed(what);
    }

private:
    ByteView data_;
};

// A number that is not negative.
Nat natural(ByteView body) {
    if (body.empty() || (body[0] & 0x80) != 0) malformed("a number");
    return Nat::from_be(body);
}

// The bytes of a bit string that has a whole number of them.
ByteView whole_bits(const Item& item) {
    if (item.body.empty() || item.body[0] != 0) malformed("a bit string");
    return item.body.subspan(1);
}

template <std::size_t N>
bool is(ByteView oid, const std::uint8_t (&wanted)[N]) {
    return equal_bytes(oid, ByteView(wanted, N));
}

// The object identifiers used here, as encoded.
constexpr std::uint8_t kRsaKey[] = {0x2A, 0x86, 0x48, 0x86, 0xF7, 0x0D, 0x01, 0x01, 0x01};       // 1.2.840.113549.1.1.1
constexpr std::uint8_t kRsaWith[] = {0x2A, 0x86, 0x48, 0x86, 0xF7, 0x0D, 0x01, 0x01};            // ... .11, .12, .13: with SHA-256, 384, 512
constexpr std::uint8_t kEcKey[] = {0x2A, 0x86, 0x48, 0xCE, 0x3D, 0x02, 0x01};                    // 1.2.840.10045.2.1
constexpr std::uint8_t kEcdsaWith[] = {0x2A, 0x86, 0x48, 0xCE, 0x3D, 0x04, 0x03};                // ... .2, .3, .4: with SHA-256, 384, 512
constexpr std::uint8_t kP256[] = {0x2A, 0x86, 0x48, 0xCE, 0x3D, 0x03, 0x01, 0x07}, kP384[] = {0x2B, 0x81, 0x04, 0x00, 0x22}, kP521[] = {0x2B, 0x81, 0x04, 0x00, 0x23};
constexpr std::uint8_t kCommonName[] = {0x55, 0x04, 0x03}, kOrganization[] = {0x55, 0x04, 0x0A}, kUnit[] = {0x55, 0x04, 0x0B};
constexpr std::uint8_t kKeyUsage[] = {0x55, 0x1D, 0x0F}, kSubjectNames[] = {0x55, 0x1D, 0x11}, kBasicConstraints[] = {0x55, 0x1D, 0x13},
                       kNameConstraints[] = {0x55, 0x1D, 0x1E}, kPolicies[] = {0x55, 0x1D, 0x20}, kExtendedKeyUsage[] = {0x55, 0x1D, 0x25};
constexpr std::uint8_t kServer[] = {0x2B, 0x06, 0x01, 0x05, 0x05, 0x07, 0x03, 0x01}, kAnyUsage[] = {0x55, 0x1D, 0x25, 0x00};

SignatureKind signature_kind(ByteView algorithm) {
    Der d(algorithm);
    const ByteView oid = d.expect(kOid, "a signature's algorithm").body;
    SignatureKind kind;
    if (oid.empty()) return kind;
    const ByteView family = oid.first(oid.size() - 1);
    const std::uint8_t last = oid.back();
    constexpr std::array hashes{Hasher::Algorithm::Sha256, Hasher::Algorithm::Sha384, Hasher::Algorithm::Sha512};
    if (is(family, kRsaWith) && last >= 11 && last <= 13) return {SignatureKind::Key::Rsa, hashes[last - 11u]};
    if (is(family, kEcdsaWith) && last >= 2 && last <= 4) return {SignatureKind::Key::Ecdsa, hashes[last - 2u]};
    return kind;   // (SHA-1, MD5, RSA-PSS, EdDSA)
}

PublicKey public_key(ByteView info) {
    Der d(info);
    Der algorithm(d.expect(kSequence, "a key's algorithm").body);
    const ByteView bits = whole_bits(d.expect(kBitString, "a key"));
    d.end("a key");
    const ByteView oid = algorithm.expect(kOid, "a key's algorithm").body;
    if (is(oid, kRsaKey)) {
        Der key(bits);
        Der numbers(key.expect(kSequence, "an RSA key").body);
        RsaPublicKey rsa;
        rsa.n = natural(numbers.expect(kInteger, "an RSA key").body);
        rsa.e = natural(numbers.expect(kInteger, "an RSA key").body);
        return rsa;
    }
    if (is(oid, kEcKey) && algorithm.tag() == kOid) {
        const ByteView name = algorithm.next().body;
        const Curve* curve = is(name, kP256) ? &p256() : is(name, kP384) ? &p384() : is(name, kP521) ? &p521() : nullptr;
        if (curve != nullptr)
            if (const std::optional<Point> p = decode_point(*curve, bits)) return EcPublicKey{curve, *p};
    }
    return {};
}

// UTCTime YYMMDDHHMMSSZ (1950 to 2049) or GeneralizedTime YYYYMMDDHHMMSSZ, as seconds since 1970.
std::int64_t time_of(const Item& item) {
    std::string_view s = as_text(item.body);
    const std::size_t year_digits = item.tag == kUtcTime ? 2 : 4;
    if ((item.tag != kUtcTime && item.tag != kGeneralizedTime) || s.size() != year_digits + 11 || s.back() != 'Z' ||
        !std::all_of(s.begin(), s.end() - 1, [](char c) { return c >= '0' && c <= '9'; }))
        malformed("a date");
    const auto take = [&s](std::size_t n) {
        int v = 0;
        std::from_chars(s.data(), s.data() + n, v);
        s.remove_prefix(n);
        return v;
    };
    int year = take(year_digits);
    if (year_digits == 2) year += year < 50 ? 2000 : 1900;
    const int month = take(2), day = take(2), hour = take(2), minute = take(2), second = take(2);
    const std::chrono::year_month_day date{std::chrono::year(year), std::chrono::month(static_cast<unsigned>(month)), std::chrono::day(static_cast<unsigned>(day))};
    if (!date.ok() || hour > 23 || minute > 59 || second > 60) malformed("a date");
    return std::chrono::sys_days(date).time_since_epoch().count() * std::int64_t{86400} + hour * 3600 + minute * 60 + second;
}

// The name to call a subject by: its common name, or its organization's.
std::string name_text(ByteView name) {
    std::string common, organization, unit;
    Der sets(name);
    while (!sets.done()) {
        Der pairs(sets.expect(kSet, "a name").body);
        while (!pairs.done()) {
            Der pair(pairs.expect(kSequence, "a name").body);
            const ByteView oid = pair.expect(kOid, "a name").body;
            const std::string value(as_text(pair.next().body));
            if (is(oid, kCommonName)) common = value;
            if (is(oid, kOrganization)) organization = value;
            if (is(oid, kUnit)) unit = value;
        }
    }
    std::string text = !common.empty() ? common : !unit.empty() ? unit : organization;
    for (char& c : text)
        if (static_cast<unsigned char>(c) < 0x20) c = '?';   // (it goes into messages)
    return text;
}

void read_extension(Certificate& c, ByteView oid, bool critical, ByteView value, std::optional<bool>& usage_signs_certificates) {
    Der d(value);
    if (is(oid, kBasicConstraints)) {
        Der in(d.expect(kSequence, "basic constraints").body);
        if (in.tag() == kBoolean) {
            const ByteView b = in.next().body;
            c.authority = b.size() == 1 && b[0] != 0;
        }
        if (in.tag() == kInteger) {
            const Nat n = natural(in.next().body);
            c.path_length = n.bit_length() > 32 ? 0xFFFFFFFFu : n.low64();
        }
    } else if (is(oid, kKeyUsage)) {
        const ByteView bits = d.expect(kBitString, "a key usage").body;
        const std::uint8_t first = bits.size() > 1 ? bits[1] : std::uint8_t{0};
        c.may_sign = (first & 0x80) != 0;
        usage_signs_certificates = (first & 0x04) != 0;
    } else if (is(oid, kExtendedKeyUsage)) {
        c.for_servers = false;
        Der in(d.expect(kSequence, "an extended key usage").body);
        while (!in.done()) {
            const ByteView use = in.expect(kOid, "an extended key usage").body;
            if (is(use, kServer) || is(use, kAnyUsage)) c.for_servers = true;
        }
    } else if (is(oid, kSubjectNames)) {
        Der in(d.expect(kSequence, "the subject's names").body);
        while (!in.done()) {
            const Item name = in.next();
            if (name.tag == 0x82) c.dns_names.push_back(text::lower(as_text(name.body)));
            if (name.tag == 0x87) c.addresses.emplace_back(name.body.begin(), name.body.end());
        }
    } else if (is(oid, kNameConstraints)) {
        c.not_understood = "name constraints";   // (critical or not: they would limit what it may sign)
    } else if (critical && !is(oid, kPolicies)) {   // (policies say how it was issued; no one of them is asked for here)
        c.not_understood = "extension " + to_hex(oid);
    }
}

std::string date_text(std::int64_t t) {
    const auto day = std::chrono::floor<std::chrono::days>(std::chrono::sys_seconds(std::chrono::seconds(t)));
    const std::chrono::year_month_day d(day);
    return std::format("{}-{:02}-{:02}", static_cast<int>(d.year()), static_cast<unsigned>(d.month()), static_cast<unsigned>(d.day()));
}

std::string wrong_date(const Certificate& c, std::int64_t now) {
    if (now >= c.not_before && now <= c.not_after) return {};
    return std::format("the certificate of {} is valid from {} to {}, and this computer's clock says {}", c.subject_text, date_text(c.not_before), date_text(c.not_after), date_text(now));
}

bool same_key(const PublicKey& a, const PublicKey& b) {
    if (const auto* x = std::get_if<RsaPublicKey>(&a))
        if (const auto* y = std::get_if<RsaPublicKey>(&b)) return x->n == y->n && x->e == y->e;
    if (const auto* x = std::get_if<EcPublicKey>(&a))
        if (const auto* y = std::get_if<EcPublicKey>(&b)) return x->curve == y->curve && x->point == y->point;
    return false;
}

// Climbs from a server's certificate to a trusted authority, trying each way up (a certificate may have been issued under two authorities).
class Climb {
public:
    Climb(const std::vector<Certificate>& sent, const std::vector<Certificate>& roots, std::int64_t now) : sent_(sent), roots_(roots), now_(now), used_(sent.size()) {}

    // `below`: how many authorities stand between `c` and the server. True when c is under a trusted authority; `why` keeps the last reason not.
    bool reaches_root(const Certificate& c, std::uint64_t below) {
        if (tries_-- == 0) return refuse("its certificates lead to too many others");
        const std::uint64_t between = below;
        for (const Certificate& root : roots_)
            if (equal_bytes(root.subject, c.issuer) && issued(root, c, between)) return true;
        for (std::size_t i = 0; i < sent_.size(); ++i) {
            const Certificate& next = sent_[i];
            if (used_[i] || !equal_bytes(next.subject, c.issuer)) continue;
            if (!issued(next, c, between)) continue;
            // (a root that a server sends along is trusted if it is one of ours, whatever signed it)
            if (std::any_of(roots_.begin(), roots_.end(), [&](const Certificate& r) { return equal_bytes(r.subject, next.subject) && same_key(r.key, next.key); })) return true;
            used_[i] = true;
            const bool up = reaches_root(next, below + 1);
            used_[i] = false;
            if (up) return true;
        }
        if (why.empty()) why = std::format("no authority that CodeBreaker trusts issued the certificate of {}", c.subject_text);
        return false;
    }
    std::string why;

private:
    bool refuse(std::string reason) {
        why = std::move(reason);
        return false;
    }
    bool issued(const Certificate& issuer, const Certificate& c, std::uint64_t between) {
        if (!issuer.authority) return refuse(std::format("{} may not issue certificates", issuer.subject_text));
        if (!issuer.not_understood.empty()) return refuse(std::format("the certificate of {} has something CodeBreaker does not understand ({})", issuer.subject_text, issuer.not_understood));
        if (!issuer.for_servers) return refuse(std::format("{} may not issue certificates for servers", issuer.subject_text));
        if (issuer.path_length && between > *issuer.path_length) return refuse(std::format("{} may not issue certificates for other authorities", issuer.subject_text));
        if (std::string date = wrong_date(issuer, now_); !date.empty()) return refuse(std::move(date));
        if (!verify_signature(issuer.key, c.signature_kind, c.signed_part, c.signature)) return refuse(std::format("the signature of the certificate of {} is not good", c.subject_text));
        return true;
    }

    const std::vector<Certificate>&sent_, &roots_;
    std::int64_t now_;
    std::vector<bool> used_;
    int tries_ = 32;
};

// The authorities' certificates in base64, by name in the file.
constexpr const char* kTrustedRoots[] = {
#include "core/trusted_roots.inc"
};

Bytes from_base64(std::string_view s) {
    Bytes out;
    out.reserve(s.size() * 3 / 4);
    std::uint32_t held = 0;
    int bits = 0;
    for (const char c : s) {
        const int v = c >= 'A' && c <= 'Z' ? c - 'A' : c >= 'a' && c <= 'z' ? c - 'a' + 26 : c >= '0' && c <= '9' ? c - '0' + 52 : c == '+' ? 62 : c == '/' ? 63 : -1;
        if (v < 0) break;   // ('=' at the end)
        held = held << 6 | static_cast<std::uint32_t>(v);
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out.push_back(static_cast<std::uint8_t>(held >> bits));
        }
    }
    return out;
}

std::optional<Bytes> ipv4(std::string_view host) {
    Bytes out;
    for (const std::string_view part : text::split(host, '.')) {
        int v = 0;
        const auto [end, error] = std::from_chars(part.data(), part.data() + part.size(), v);
        if (error != std::errc() || end != part.data() + part.size() || v < 0 || v > 255) return std::nullopt;
        out.push_back(static_cast<std::uint8_t>(v));
    }
    return out.size() == 4 ? std::optional(out) : std::nullopt;
}

}  // namespace

bool verify_signature(const PublicKey& key, SignatureKind kind, ByteView message, ByteView signature) {
    Hasher hasher(kind.hash);
    hasher.update(message);
    const Bytes digest = hasher.finish();
    if (const auto* rsa = std::get_if<RsaPublicKey>(&key); rsa != nullptr && kind.key == SignatureKind::Key::Rsa) {
        const std::size_t bits = rsa->n.bit_length(), size = (bits + 7) / 8;
        if (bits < 2048 || bits > 8192 || !rsa->n.is_odd() || !rsa->e.is_odd() || rsa->e < Nat(3) || rsa->e.bit_length() > 32) return false;
        const Nat s = Nat::from_be(signature);
        if (signature.size() != size || s >= rsa->n) return false;
        // 0, 1, FF..., 0, DigestInfo: the whole of it is compared, nothing in it is parsed
        const std::uint8_t which = digest.size() == 32 ? 1 : digest.size() == 48 ? 2 : 3;
        Bytes info{0x30, static_cast<std::uint8_t>(17 + digest.size()), 0x30, 0x0D, 0x06, 0x09, 0x60, 0x86, 0x48, 0x01, 0x65, 0x03, 0x04, 0x02, which, 0x05, 0x00,
                   0x04, static_cast<std::uint8_t>(digest.size())};
        append(info, digest);
        Bytes wanted(size, 0xFF);
        wanted[0] = 0;
        wanted[1] = 1;
        wanted[size - info.size() - 1] = 0;
        std::copy(info.begin(), info.end(), wanted.end() - static_cast<std::ptrdiff_t>(info.size()));
        return equal_bytes(Nat::pow_mod(s, rsa->e, rsa->n).to_be(size), wanted);
    }
    if (const auto* ec = std::get_if<EcPublicKey>(&key); ec != nullptr && kind.key == SignatureKind::Key::Ecdsa) {
        try {
            Der d(signature);
            Der numbers(d.expect(kSequence, "a signature").body);
            const Nat r = natural(numbers.expect(kInteger, "a signature").body), s = natural(numbers.expect(kInteger, "a signature").body);
            numbers.end("a signature");
            d.end("a signature");
            return ecdsa_verify(*ec->curve, ec->point, digest, r, s);
        } catch (const FormatError&) {
            return false;
        }
    }
    return false;
}

Certificate read_certificate(ByteView der) {
    Der file(der);
    Der outer(file.expect(kSequence, "no sequence").body);
    file.end("more after it");
    const Item to_be_signed = outer.expect(kSequence, "no signed part");
    const Item algorithm = outer.expect(kSequence, "no signature algorithm");
    Certificate c;
    c.signed_part.assign(to_be_signed.whole.begin(), to_be_signed.whole.end());
    const ByteView signature = whole_bits(outer.expect(kBitString, "no signature"));
    c.signature.assign(signature.begin(), signature.end());
    c.signature_kind = signature_kind(algorithm.body);

    Der d(to_be_signed.body);
    if (d.tag() == 0xA0) d.next();   // the version: what version 3 adds is looked for below
    d.expect(kInteger, "no serial number");
    if (!equal_bytes(d.expect(kSequence, "no signature algorithm").whole, algorithm.whole)) malformed("two signature algorithms");
    const Item issuer = d.expect(kSequence, "no issuer");
    c.issuer.assign(issuer.whole.begin(), issuer.whole.end());
    Der dates(d.expect(kSequence, "no dates").body);
    c.not_before = time_of(dates.next());
    c.not_after = time_of(dates.next());
    const Item subject = d.expect(kSequence, "no subject");
    c.subject.assign(subject.whole.begin(), subject.whole.end());
    c.subject_text = name_text(subject.body);
    c.key = public_key(d.expect(kSequence, "no key").body);
    while (!d.done() && d.tag() != 0xA3) d.next();   // (two identifiers no one uses)
    std::optional<bool> usage_signs_certificates;
    if (!d.done()) {
        Der wrapped(d.next().body);
        Der list(wrapped.expect(kSequence, "extensions").body);
        std::vector<ByteView> seen;
        while (!list.done()) {
            Der one(list.expect(kSequence, "an extension").body);
            const ByteView oid = one.expect(kOid, "an extension").body;
            if (std::any_of(seen.begin(), seen.end(), [&](ByteView s) { return equal_bytes(s, oid); })) malformed("the same extension twice");
            seen.push_back(oid);
            bool critical = false;
            if (one.tag() == kBoolean) {
                const ByteView b = one.next().body;
                critical = b.size() == 1 && b[0] != 0;
            }
            read_extension(c, oid, critical, one.expect(kOctetString, "an extension").body, usage_signs_certificates);
        }
    }
    if (usage_signs_certificates && !*usage_signs_certificates) c.authority = false;
    return c;
}

const std::vector<Certificate>& trusted_roots() {
    static const std::vector<Certificate> roots = [] {
        std::vector<Certificate> list;
        for (const char* one : kTrustedRoots) list.push_back(read_certificate(from_base64(one)));
        return list;
    }();
    return roots;
}

bool names_host(const Certificate& c, std::string_view host) {
    std::string wanted = text::lower(host);
    if (const std::optional<Bytes> address = ipv4(wanted))
        return std::any_of(c.addresses.begin(), c.addresses.end(), [&](const Bytes& a) { return equal_bytes(a, *address); });
    if (wanted.ends_with('.')) wanted.pop_back();
    if (wanted.empty()) return false;
    return std::any_of(c.dns_names.begin(), c.dns_names.end(), [&](std::string_view name) {
        if (!name.starts_with("*.")) return name == wanted;
        const std::string_view rest = name.substr(1);   // ".example.org": two names at least
        const std::size_t dot = wanted.find('.');
        return std::count(rest.begin(), rest.end(), '.') >= 2 && dot != std::string::npos && dot > 0 && std::string_view(wanted).substr(dot) == rest;
    });
}

std::string check_server(std::span<const Bytes> chain, std::string_view host, std::int64_t now, const std::vector<Certificate>& roots) {
    if (chain.empty()) return "the server sent no certificate";
    if (chain.size() > 16) return "the server sent too many certificates";
    Certificate own;
    std::vector<Certificate> others;
    try {
        own = read_certificate(chain[0]);
    } catch (const FormatError& e) {
        return std::string("the server's certificate cannot be read: ") + e.what();
    }
    for (const Bytes& der : chain.subspan(1)) {
        try {
            others.push_back(read_certificate(der));
        } catch (const FormatError&) {   // (one that is not needed does no harm; if it is, the climb says what is missing)
        }
    }
    if (!names_host(own, host)) {
        std::string names;
        for (std::size_t i = 0; i < own.dns_names.size() && i < 3; ++i) names += (i == 0 ? "" : ", ") + own.dns_names[i];
        return std::format("the certificate is for {}, not {}", names.empty() ? own.subject_text : names, host);
    }
    if (std::string date = wrong_date(own, now); !date.empty()) return date;
    if (!own.not_understood.empty()) return "the server's certificate has something CodeBreaker does not understand (" + own.not_understood + ")";
    if (!own.for_servers) return "the certificate is not for a server";
    Climb climb(others, roots, now);
    return climb.reaches_root(own, 0) ? std::string() : climb.why;
}

}  // namespace cb::crypto
