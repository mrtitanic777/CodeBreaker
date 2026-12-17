// PeFile: the file's bytes, and the fields of its headers read as little-endian integers of the size asked for.
// Reading past the end throws PeFormatError, which the requests turn into CB_STATUS_INVALID_IMAGE_FORMAT.
#pragma once

#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <string>

namespace FormatsPe {

struct PeFormatError : std::runtime_error {
    using std::runtime_error::runtime_error;
};

struct PeFile {
    const std::uint8_t* bytes = nullptr;
    std::size_t size = 0;

    bool Contains(std::uint64_t offset, std::uint64_t count) const { return offset <= size && count <= size - offset; }

    // The `Width`-byte little-endian field at `offset`.
    template <std::size_t Width>
    std::uint64_t Field(std::uint64_t offset) const {
        static_assert(Width == 1 || Width == 2 || Width == 4 || Width == 8);
        if (!Contains(offset, Width)) {
            throw PeFormatError("field past the end of the file");
        }
        std::uint64_t value = 0;
        for (std::size_t i = Width; i-- > 0;) {
            value = (value << 8) | bytes[offset + i];
        }
        return value;
    }

    // A NUL-terminated string at `offset` of at most `limit` bytes; the rest of the file when shorter.
    std::string Text(std::uint64_t offset, std::size_t limit) const {
        std::string text;
        for (std::uint64_t at = offset; at < size && text.size() < limit && bytes[at] != 0; ++at) {
            text += static_cast<char>(bytes[at]);
        }
        return text;
    }
};

}  // namespace FormatsPe
