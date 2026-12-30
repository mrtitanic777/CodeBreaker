// Numbers put into the tables of a program.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>

#include "core/bytes.hpp"

namespace cb::build::linking {

inline void put(Bytes& out, std::uint32_t v, int size) {
    for (int i = 0; i < size; ++i) out.push_back(static_cast<std::uint8_t>(v >> (8 * i)));
}
inline void put_at(Bytes& out, std::size_t at, std::uint32_t v, int size) {
    for (int i = 0; i < size; ++i) out.at(at + static_cast<std::size_t>(i)) = static_cast<std::uint8_t>(v >> (8 * i));
}
inline std::uint32_t number_at(ByteView bytes, std::size_t at, int size) {
    std::uint32_t v = 0;
    for (int i = 0; i < size; ++i) v |= static_cast<std::uint32_t>(bytes[at + static_cast<std::size_t>(i)]) << (8 * i);
    return v;
}
// A text with its length before it.
inline void put_text(Bytes& out, std::string_view text) {
    text = text.substr(0, 0xFF);
    out.push_back(static_cast<std::uint8_t>(text.size()));
    append(out, as_bytes(text));
}
// The next multiple of `unit`.
constexpr std::uint32_t up_to(std::uint32_t v, std::uint32_t unit) { return (v + unit - 1) / unit * unit; }
inline void fill_up_to(Bytes& out, std::size_t unit) {
    while (out.size() % unit != 0) out.push_back(0);
}

}  // namespace cb::build::linking
