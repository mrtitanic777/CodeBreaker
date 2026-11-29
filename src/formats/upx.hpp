// formats/upx.hpp -- UPX, the executable packer: find how a Windows program was packed, and undo its compression.
//
//     std::optional<PackHeader> h = upx::find_pack_header(file);   // nullopt: not packed by UPX
//     Bytes unpacked = upx::decompress(file, *h);                    // the program's packed bytes, decompressed
//
// A Windows program packed by UPX has three sections: UPX0, raw size 0 (the space the program is decompressed into), UPX1
// (the compressed program, from the start of its raw data, then the loader), and the resources. The PackHeader, "UPX!" then
// 28 bytes, says how it was packed (little-endian, version 10 and later):
//
//     +0  "UPX!"   +4 version   +5 format   +6 method   +7 level
//     +8  u_adler (of the program before compression)   +12 c_adler (of the compressed stream)
//     +16 u_len    +20 c_len    +24 u_file_size (the original file's size)
//     +28 filter   +29 filter_cto   +30 (unused)   +31 checksum: the sum of bytes 4..30, mod 251
//
// The compressed stream is the first c_len bytes of the first section with raw data. NRV2B (method 2) is UCL's LZ77 with
// a bit stream read as little-endian 32-bit words: a 1 bit is a literal byte; else a match, its offset and length coded in
// gamma-like bit pairs, an offset of 0xFFFFFFFF ending the stream. Decompressed, the program is laid out by its sections'
// addresses from the first section's, and is not yet the original: its code is still filtered (the E8/E9 calls and jumps
// of `filter`), and each address a base relocation names is kept big-endian, less the image base and the first section's
// address. Undoing those and rebuilding the program's headers, imports and relocations are steps of their own.
#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>

#include "core/bytes.hpp"

namespace cb::formats::upx {

inline constexpr std::uint8_t kNrv2bLe32 = 2;
inline constexpr std::uint8_t kNrv2dLe32 = 5;
inline constexpr std::uint8_t kNrv2eLe32 = 8;
inline constexpr std::uint8_t kLzma = 14;

struct PackHeader {
    std::size_t at = 0;   // the file offset of "UPX!"
    std::uint8_t version = 0, format = 0, method = 0, level = 0;
    std::uint32_t u_adler = 0, c_adler = 0;
    std::uint32_t u_len = 0, c_len = 0, u_file_size = 0;
    std::uint8_t filter = 0, filter_cto = 0;
};

// The first PackHeader in `file` whose checksum holds (version 10 and later), or nullopt when there is none.
std::optional<PackHeader> find_pack_header(ByteView file);

// `src`, an NRV2B (little-endian 32-bit bit words) stream, decompressed to exactly `out_len` bytes. FormatError when the
// stream is damaged: a match reaching before the output's start, more or less output than `out_len`, input left over;
// TruncatedError when it ends early.
Bytes nrv2b_decompress(ByteView src, std::size_t out_len);

// The program a UPX-packed Windows `file` holds, decompressed (still filtered): the compressed stream checked against the
// header's c_adler, decompressed by its method. FormatError when the file is not what the header says, or the method is
// not yet one this reads (NRV2B only).
Bytes decompress(ByteView file, const PackHeader& header);

}  // namespace cb::formats::upx
