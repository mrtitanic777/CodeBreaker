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
#include <span>
#include <vector>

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
// The same for any of UCL's NRV methods UPX writes for Windows files: NRV2B (2), NRV2D (5) or NRV2E (8). NRV2D and NRV2E code
// the match offset in pairs that may step back, carry the length's first bit in the offset's low bit, and lengthen a match
// that reaches back more than 0x500 bytes (NRV2B: 0xD00).
Bytes nrv_decompress(ByteView src, std::size_t out_len, std::uint8_t method);
// `src`, an LZMA stream as UPX writes it (method 14): two bytes of properties (((lc + lp) << 3) | pb, then (lp << 4) | lc),
// then the range coder's data; decompressed to exactly `out_len` bytes, every byte of `src` read.
Bytes lzma_decompress(ByteView src, std::size_t out_len);

// The program a UPX-packed Windows `file` holds, decompressed (still filtered): the compressed stream (just after the
// header) checked against the header's c_adler, decompressed by its method. FormatError when the file is not what the
// header says, or the method is not yet one this reads (NRV2B only).
Bytes decompress(ByteView file, const PackHeader& header);

// Undo UPX's filter `id` over `code` (the filtered buffer: the program's code), with the header's `cto` and `addvalue` (the
// code's place in the decompressed program). The call tricks with jumps and conditional jumps (0x46, 0x49: ctok) are
// undone: a call (E8), jump (E9) or conditional jump (0F 8x) whose operand begins with `cto` has it back as the
// little-endian displacement. FormatError for a filter this does not undo yet.
void unfilter(std::span<std::uint8_t> code, std::uint8_t id, std::uint8_t cto, std::uint32_t addvalue);

// The positions UPX's packed relocation list `stream` names (offsets into `image`: deltas from -4, a byte each below 0xF0,
// else 0xF0 + the high bits and a 16-bit word, or F0 00 00 and a 32-bit word; 0 ends it), each value there turned back to
// little-endian (`bits` 32 or 64). `used` gets the stream's length with its end. FormatError on a damaged list.
std::vector<std::uint32_t> unoptimize_relocs(ByteView stream, std::span<std::uint8_t> image, int bits, std::size_t* used = nullptr);

// A UPX-packed Windows program (32- or 64-bit), unpacked as UPX's own unpacker gives it back: decompressed and
// unfiltered; its headers and section table those UPX kept; its imports, relocations and data directories rebuilt; its
// stub and overlay as they are. What UPX does not keep is not invented: the debug directory, the IAT directory and the
// import hints are cleared, as `upx -d` clears them. FormatError when it is not packed by UPX, or packed in a way this does
// not undo yet (a method other than NRV2B, a filter other than the call tricks, resources or exports UPX moved).
struct Unpacked {
    Bytes file;
    PackHeader header;
};
Unpacked unpack(ByteView file);

}  // namespace cb::formats::upx
