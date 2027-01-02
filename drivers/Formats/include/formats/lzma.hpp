// formats/lzma.hpp -- LZMA: the decoder for a stream whose properties and output size are known, and for the ".lzma" form with its
// header; and the encoder of that form.
//
// UPX keeps the properties in two bytes of its own (formats/upx.hpp); UEFI firmware stores the 13-byte header of the LZMA SDK: a byte of
// properties ((pb * 5 + lp) * 9 + lc), the dictionary's size and the output's size (formats/uefi.hpp).
#pragma once

#include <cstddef>
#include <cstdint>

#include "core/bytes.hpp"

namespace cb::formats::lzma {

struct Properties {
    unsigned lc = 3, lp = 0, pb = 2;   // literal context bits (0..8), literal position bits (0..4), position bits (0..4)
};

// The range coder's data decompressed to exactly `out_len` bytes; `used` gets how many bytes of `src` were read. FormatError when the
// stream is damaged or the properties are out of range, TruncatedError when it ends early.
Bytes decompress(ByteView src, const Properties& properties, std::size_t out_len, std::size_t* used = nullptr);

// A stream with the 13-byte header. What lies behind the stream is not looked at. FormatError when the output's size is not in the header.
Bytes decompress_with_header(ByteView src);

// `data` packed, with the 13-byte header. `dictionary` is how far back a match may reach, and what the header says of it: a reader sets aside
// that much memory, so a stream that takes another's place should keep its size.
Bytes compress_with_header(ByteView data, std::uint32_t dictionary = 1u << 24, const Properties& properties = {});

// The x86 filter of the LZMA SDK undone (in place): each call and jump (E8, E9) it changed has its displacement again.
void unfilter_x86(ByteSpan code);

}  // namespace cb::formats::lzma
