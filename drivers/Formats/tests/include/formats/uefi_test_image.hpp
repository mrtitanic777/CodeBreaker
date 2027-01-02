// uefi_test_image.hpp -- UEFI firmware made for the tests: volumes, files and sections as the specification has them (no vendor's image is
// in the repository).
#pragma once

#include <algorithm>
#include <cstdint>
#include <initializer_list>
#include <string>
#include <string_view>
#include <utility>

#include "core/bytes.hpp"
#include "formats/deflate.hpp"

namespace cb::formats::uefi_test {

inline void put(Bytes& b, std::size_t at, std::uint64_t v, unsigned bytes) {
    for (unsigned k = 0; k < bytes; ++k) b.at(at + k) = static_cast<std::uint8_t>(v >> (8 * k));
}
inline Bytes joined(std::initializer_list<Bytes> parts) {
    Bytes out;
    for (const Bytes& p : parts) append(out, p);
    return out;
}

// "8c8ce578-8a3d-4f1c-9935-896185c32dd3" as its 16 bytes.
inline Bytes guid(std::string_view text) {
    Bytes plain;
    for (std::size_t k = 0; k < text.size(); ++k) {
        if (text[k] == '-') continue;
        plain.push_back(static_cast<std::uint8_t>(std::stoul(std::string(text.substr(k, 2)), nullptr, 16)));
        ++k;
    }
    std::reverse(plain.begin(), plain.begin() + 4);
    std::reverse(plain.begin() + 4, plain.begin() + 6);
    std::reverse(plain.begin() + 6, plain.begin() + 8);
    return plain;
}
inline constexpr std::string_view kFfs2 = "8c8ce578-8a3d-4f1c-9935-896185c32dd3", kFfs3 = "5473c07a-3dcb-4dca-bd6f-1e9689e7349a";

inline Bytes wide(std::string_view text) {
    Bytes out;
    for (const char c : text) {
        out.push_back(static_cast<std::uint8_t>(c));
        out.push_back(0);
    }
    out.resize(out.size() + 2);
    return out;
}

inline Bytes section(std::uint8_t type, const Bytes& body) {
    Bytes out(4, 0);
    put(out, 0, body.size() + 4, 3);
    out[3] = type;
    append(out, body);
    return out;
}
// Sections one behind the other, each at a multiple of 4.
inline Bytes sections(std::initializer_list<Bytes> parts) {
    Bytes out;
    for (const Bytes& p : parts) {
        out.resize((out.size() + 3) / 4 * 4);
        append(out, p);
    }
    return out;
}
inline Bytes guided(std::string_view method, const Bytes& data, std::uint16_t attributes = 1) {
    Bytes head = guid(method);
    head.resize(20);
    put(head, 16, 24, 2);
    put(head, 18, attributes, 2);
    return section(0x02, joined({head, data}));
}
// As AMD packs the volume the processor starts with.
inline Bytes zlib_amd(const Bytes& data) {
    const Bytes packed = deflate::compress(data);
    Bytes head(0x100, 0);
    put(head, 0x14, packed.size(), 4);
    return guided("ce3233f5-2cd6-4d87-9152-4a238bb6d1c4", joined({head, packed}));
}

inline Bytes file(std::string_view name, std::uint8_t type, const Bytes& body, bool checked = false) {
    Bytes f = guid(name);
    f.resize(24);
    f[18] = type;
    f[19] = checked ? 0x40 : 0;
    put(f, 20, body.size() + 24, 3);
    std::uint8_t sum = 0;
    for (const std::uint8_t b : f) sum = static_cast<std::uint8_t>(sum + b);
    f[16] = static_cast<std::uint8_t>(0 - sum);
    sum = 0;
    for (const std::uint8_t b : body) sum = static_cast<std::uint8_t>(sum + b);
    f[17] = checked ? static_cast<std::uint8_t>(0 - sum) : std::uint8_t{0xAA};
    f[23] = 0xF8;   // (written in full, in a chip whose erased bits are 1)
    append(f, body);
    return f;
}

// A volume of `size` bytes with these files, each at a multiple of 8.
inline Bytes volume(std::initializer_list<Bytes> files, std::size_t size, std::string_view system = kFfs2) {
    constexpr std::size_t kHead = 72;
    Bytes v(kHead, 0);
    const Bytes id = guid(system);
    std::copy(id.begin(), id.end(), v.begin() + 16);
    put(v, 32, size, 8);
    put(v, 40, 0x4856465F, 4);   // "_FVH"
    put(v, 44, 0x0004FEFF, 4);
    put(v, 48, kHead, 2);
    v[55] = 2;
    put(v, 56, size / 16, 4);
    put(v, 60, 16, 4);
    std::uint16_t sum = 0;
    for (std::size_t k = 0; k < kHead; k += 2) sum = static_cast<std::uint16_t>(sum + (v[k] | v[k + 1] << 8));
    put(v, 50, static_cast<std::uint16_t>(0 - sum), 2);
    for (const Bytes& f : files) {
        v.resize((v.size() + 7) / 8 * 8, 0xFF);
        append(v, f);
    }
    v.resize(size, 0xFF);
    return v;
}

// A PE32+ file of one section: 16 bytes of code at 1000h, in the file at 200h.
inline Bytes program(std::uint8_t mark = 0xC3) {
    Bytes p(0x400, 0);
    p[0] = 'M';
    p[1] = 'Z';
    put(p, 0x3C, 0x80, 4);
    put(p, 0x80, 0x4550, 4);
    put(p, 0x84, 0x8664, 2);
    put(p, 0x86, 1, 2);
    put(p, 0x94, 0xF0, 2);
    put(p, 0x96, 0x22, 2);
    const std::size_t opt = 0x98;
    put(p, opt, 0x20B, 2);
    put(p, opt + 4, 0x200, 4);
    put(p, opt + 16, 0x1000, 4);
    put(p, opt + 20, 0x1000, 4);
    put(p, opt + 32, 0x1000, 4);
    put(p, opt + 36, 0x200, 4);
    put(p, opt + 56, 0x2000, 4);
    put(p, opt + 60, 0x200, 4);
    put(p, opt + 68, 11, 2);
    put(p, opt + 108, 16, 4);
    const std::size_t s = opt + 0xF0;
    for (std::size_t k = 0; k < 5; ++k) p[s + k] = static_cast<std::uint8_t>(".text"[k]);
    put(p, s + 8, 16, 4);
    put(p, s + 12, 0x1000, 4);
    put(p, s + 16, 0x200, 4);
    put(p, s + 20, 0x200, 4);
    put(p, s + 36, 0x60000020, 4);
    p[0x200] = mark;
    return p;
}
// The same with the short header.
inline Bytes te_program() {
    const Bytes pe = program();
    constexpr std::size_t kTable = 0x98 + 0xF0;
    Bytes te(40, 0);
    te[0] = 'V';
    te[1] = 'Z';
    put(te, 2, 0x8664, 2);
    te[4] = 1;
    te[5] = 11;
    put(te, 6, kTable, 2);
    put(te, 8, 0x1000, 4);
    put(te, 12, 0x1000, 4);
    append(te, ByteView(pe).subspan(kTable));
    return te;
}

inline constexpr std::string_view kDriver = "11111111-2222-3333-4444-555555555555", kPei = "22222222-2222-3333-4444-555555555555",
                                  kPicture = "33333333-2222-3333-4444-555555555555", kVariables = "44444444-2222-3333-4444-555555555555",
                                  kNeeded = "a1b2c3d4-0102-0304-0506-0708090a0b0c", kOwner = "01020304-0506-0708-090a-0b0c0d0e0f10";

// AMI's store: a variable with an older value, one deleted.
inline Bytes variables() {
    const auto record = [](std::uint8_t attributes, std::uint32_t next, const Bytes& body) {
        Bytes r = to_bytes("NVAR");
        r.resize(10);
        put(r, 4, body.size() + 10, 2);
        put(r, 6, next, 3);
        r[9] = attributes;
        append(r, body);
        return r;
    };
    Bytes s = record(0x82, 0xFFFFFF, joined({Bytes{0}, to_bytes("Setup"), Bytes{0, 1, 2, 3}}));
    put(s, 6, s.size(), 3);   // (the newer value is the next record)
    append(s, record(0x88, 0xFFFFFF, {9, 8, 7}));
    append(s, record(0x02, 0xFFFFFF, joined({Bytes{0}, to_bytes("Gone"), Bytes{0, 5}})));
    s.resize(256, 0xFF);
    append(s, guid(kOwner));
    return s;
}

// A whole chip: blank room, a volume with a driver in a packed volume, one with a module of the TE form, a picture and the variables.
inline Bytes image() {
    const Bytes needs = joined({Bytes{0x02}, guid(kNeeded), Bytes{0x06, 0x05, 0x03, 0x08}});
    const Bytes inner = volume({file(kDriver, 0x07, sections({section(0x13, needs), section(0x10, program()), section(0x15, wide("Setup")),
                                                              section(0x14, joined({Bytes{7, 0}, wide("1.2")}))}), true)}, 0x1000);
    const Bytes packed = zlib_amd(sections({section(0x19, Bytes(4, 0)), section(0x17, inner)}));
    Bytes chip(0x1000, 0xFF);
    chip[0x800] = 0x42;
    append(chip, volume({file("55555555-2222-3333-4444-555555555555", 0x0B, packed)}, 0x2000));
    append(chip, volume({file(kPei, 0x06, section(0x12, te_program())), file(kPicture, 0x02, section(0x19, joined({to_bytes("\x89PNG"), Bytes(12, 1)}))),
                         file(kVariables, 0x01, variables())}, 0x2000, kFfs3));
    return chip;
}

}  // namespace cb::formats::uefi_test
