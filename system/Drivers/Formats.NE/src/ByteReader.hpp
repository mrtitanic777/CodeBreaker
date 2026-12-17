// ByteReader: little-endian reads from a file's bytes, checked against its end. A read past the end throws
// ImageFormatError, which the driver's requests turn into CB_STATUS_INVALID_IMAGE_FORMAT.
#pragma once

#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <string>

namespace FormatsNe {

struct ImageFormatError : std::runtime_error {
    using std::runtime_error::runtime_error;
};

struct ByteReader {
    const std::uint8_t* bytes = nullptr;
    std::size_t size = 0;

    bool Has(std::uint64_t offset, std::uint64_t count) const { return offset <= size && count <= size - offset; }

    void Require(std::uint64_t offset, std::uint64_t count) const {
        if (!Has(offset, count)) {
            throw ImageFormatError("read past the end of the file");
        }
    }

    std::uint8_t U8(std::uint64_t offset) const {
        Require(offset, 1);
        return bytes[offset];
    }

    std::uint16_t U16(std::uint64_t offset) const {
        Require(offset, 2);
        return static_cast<std::uint16_t>(bytes[offset] | (bytes[offset + 1] << 8));
    }

    std::uint32_t U32(std::uint64_t offset) const { return U16(offset) | (std::uint32_t{U16(offset + 2)} << 16); }

    // A string of `count` Latin-1 bytes, as UTF-8.
    std::string Latin1(std::uint64_t offset, std::size_t count) const {
        Require(offset, count);
        std::string text;
        for (std::size_t i = 0; i < count; ++i) {
            std::uint8_t c = bytes[offset + i];
            if (c < 0x80) {
                text += static_cast<char>(c);
            } else {
                text += static_cast<char>(0xC0 | (c >> 6));
                text += static_cast<char>(0x80 | (c & 0x3F));
            }
        }
        return text;
    }
};

}  // namespace FormatsNe
