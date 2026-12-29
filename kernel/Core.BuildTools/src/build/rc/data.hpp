// The bytes of a resource, put together piece by piece. Texts are bytes in 16 bits and characters of 16 bits in 32.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>

#include "build/rc/options.hpp"
#include "build/rc/reader.hpp"
#include "core/bytes.hpp"

namespace cb::build::rc {

class Data {
public:
    explicit Data(const Options& options) : is_32_(options.is_32), code_page_(options.code_page) {}

    void u8(std::uint32_t v) { bytes_.push_back(static_cast<std::uint8_t>(v)); }
    void u16(std::uint32_t v) {
        u8(v);
        u8(v >> 8);
    }
    void u32(std::uint32_t v) {
        u16(v);
        u16(v >> 16);
    }
    void bytes(ByteView b) { append(bytes_, b); }
    void text(const Text& t);                       // up to its first NUL, and a NUL
    void text(std::string_view s) { text(Text{std::string(s), {}, false}); }
    // A number behind FFh (or FFFFh), or a text.
    void name(const Name& n);
    void align() {
        while (bytes_.size() % 4 != 0) bytes_.push_back(0);
    }
    // The values of an RCDATA: numbers of 16 or, with an L, 32 bits and texts as they are.
    void value(const Number& n) { n.is_long ? u32(n.value) : u16(n.value); }
    void raw(const Text& t);

    void set16(std::size_t at, std::uint32_t v) {
        bytes_[at] = static_cast<std::uint8_t>(v);
        bytes_[at + 1] = static_cast<std::uint8_t>(v >> 8);
    }
    void or8(std::size_t at, std::uint8_t bits) { bytes_[at] |= bits; }
    void remove_last(std::size_t count) { bytes_.resize(bytes_.size() - count); }
    std::size_t size() const { return bytes_.size(); }
    Bytes take() { return std::move(bytes_); }

private:
    Bytes bytes_;
    bool is_32_;
    int code_page_;
};

// The values up to END, whose BEGIN was read.
void put_values(Reader& in, Data& out, Say fault);

}  // namespace cb::build::rc
