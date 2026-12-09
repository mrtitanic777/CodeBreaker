// core/bytes_read.hpp -- the one set of unchecked little- and big-endian readers over a ByteView.
//
// `endian::le32(view, at)` is the 32-bit little-endian value whose first byte is view[at]. These readers do NOT test the
// range: the caller has already established that the bytes are inside the view (a header whose size was tested, a record
// sized by its own table), and a read past the end is as undefined as view[at] itself. Where the offset comes from an
// untrusted file and has not been tested, use the checked readers instead: io::ByteReader (throws TruncatedError), or the
// formats readers `get` / `try_get` / `get_or_zero` in formats/read.hpp.
//
// Each reader returns the unsigned type of its width, so a 16-bit value promotes to int and a 32-bit value stays unsigned.
#pragma once

#include <cstddef>
#include <cstdint>

#include "core/bytes.hpp"

namespace cb::endian {

constexpr std::uint16_t le16(ByteView d, std::size_t at) { return static_cast<std::uint16_t>(d[at] | d[at + 1] << 8); }
constexpr std::uint32_t le32(ByteView d, std::size_t at) {
    return static_cast<std::uint32_t>(d[at]) | static_cast<std::uint32_t>(d[at + 1]) << 8 |
           static_cast<std::uint32_t>(d[at + 2]) << 16 | static_cast<std::uint32_t>(d[at + 3]) << 24;
}
constexpr std::uint64_t le64(ByteView d, std::size_t at) {
    return static_cast<std::uint64_t>(le32(d, at)) | static_cast<std::uint64_t>(le32(d, at + 4)) << 32;
}
constexpr std::uint16_t be16(ByteView d, std::size_t at) { return static_cast<std::uint16_t>(d[at] << 8 | d[at + 1]); }
constexpr std::uint32_t be32(ByteView d, std::size_t at) {
    return static_cast<std::uint32_t>(d[at]) << 24 | static_cast<std::uint32_t>(d[at + 1]) << 16 |
           static_cast<std::uint32_t>(d[at + 2]) << 8 | d[at + 3];
}
constexpr std::uint64_t be64(ByteView d, std::size_t at) {
    return static_cast<std::uint64_t>(be32(d, at)) << 32 | be32(d, at + 4);
}

}  // namespace cb::endian
