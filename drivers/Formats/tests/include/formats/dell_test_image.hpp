// dell_test_image.hpp -- a Dell BIOS update made for the tests: a small PE file, and behind it a chip's image with a chain of blocks as
// Dell's updates have them (none of Dell's own code is in the repository).
#pragma once

#include <algorithm>
#include <cstdint>
#include <string>

#include "core/bytes.hpp"
#include "formats/deflate.hpp"

namespace cb::formats::dell_test {

inline void put16(Bytes& b, std::size_t at, std::uint32_t v) {
    b.at(at) = static_cast<std::uint8_t>(v);
    b.at(at + 1) = static_cast<std::uint8_t>(v >> 8);
}
inline void put32(Bytes& b, std::size_t at, std::uint32_t v) {
    put16(b, at, v & 0xFFFF);
    put16(b, at + 2, v >> 16);
}

// The simplest packed form of some data: every byte as it is, or the byte before it again.
inline Bytes packed(ByteView data) {
    Bytes out;
    for (std::size_t at = 0; at < data.size();) {
        std::size_t run = 0;
        while (at > 0 && at + run < data.size() && run < 256 && data[at + run] == data[at - 1]) ++run;
        if (run >= 3) {
            out.push_back(0xE0);
            out.push_back(static_cast<std::uint8_t>(run - 1));
            at += run;
            continue;
        }
        out.push_back(0x00);
        out.push_back(data[at++]);
    }
    return out;
}

inline void add_block(Bytes& rom, std::uint8_t id, ByteView stored) {
    rom.push_back(static_cast<std::uint8_t>(stored.size()));
    rom.push_back(static_cast<std::uint8_t>(stored.size() >> 8));
    rom.push_back(id);
    append(rom, stored);
}

// 3 x 2 pixels of 16 colours: red, green, blue / green, red, red.
inline Bytes small_picture() {
    return {0, 0, 3, 3, 0, 2, 0, 3, 0, /* blue, green, red, 0 */ 0, 0, 255, 0, 0, 255, 0, 0, 255, 0, 0, 0, 0x01, 0x20, 0, 0, 0x10, 0x00, 0, 0, 0, 0};
}

inline Bytes option_rom() {
    Bytes rom(1024, 0);
    rom[0] = 0x55;
    rom[1] = 0xAA;
    rom[2] = 2;
    rom[3] = 0xCB;   // retf
    unsigned sum = 0;
    for (const std::uint8_t b : rom) sum += b;
    rom[1023] = static_cast<std::uint8_t>(0x100 - (sum & 0xFF));
    return rom;
}

inline const Bytes kStored = {0x15, 0xFF, 0x44, 0x53};   // (a copy from before the beginning: not packed data)

inline Bytes chip_image() {
    Bytes low(0x8000, 0), high(0x8000, 0);
    const std::string name = "Dimension 9999";
    std::copy(name.begin(), name.end(), high.begin() + 0x100);
    high[0xE05B - 0x8000] = 0xE9;
    high[0xF841 - 0x8000] = 0xFB;
    high[0xF065 - 0x8000] = 0xCF;
    Bytes rom;
    add_block(rom, 1, packed(low));
    add_block(rom, 2, packed(high));
    add_block(rom, 3, packed(option_rom()));
    add_block(rom, 0x15, kStored);
    add_block(rom, 0x1A, packed(small_picture()));
    rom.resize(0x10000, 0xFF);
    return rom;
}

inline Bytes updater(std::size_t cut = 0) {
    Bytes file(0x400, 0);
    file[0] = 'M';
    file[1] = 'Z';
    put32(file, 0x3C, 0x80);
    file[0x80] = 'P';
    file[0x81] = 'E';
    put16(file, 0x84, 0x14C);
    put16(file, 0x86, 1);        // one section
    put16(file, 0x94, 0xE0);     // the optional header's size
    put16(file, 0x98, 0x10B);
    put32(file, 0x178 + 16, 0x200);
    put32(file, 0x178 + 20, 0x200);
    append(file, as_bytes("DellBIOS"));
    file.resize(file.size() + 10);
    Bytes image = chip_image();
    Bytes trailer = to_bytes("....$RBU....Copyright 2006 Dell Computer CorporationA07");
    trailer.resize(0x5C);
    append(image, trailer);
    Bytes gzip = deflate::compress(image, 9, deflate::Wrap::gzip);
    gzip.resize(gzip.size() - cut);
    append(file, gzip);
    return file;
}

}  // namespace cb::formats::dell_test
