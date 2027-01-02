// decompile/frame_code.hpp -- what an instruction's text says of a function's frame, for what shows frames to the decompiler (try_frames.cpp, catch_frames.cpp).
#pragma once

#include <array>
#include <compare>
#include <cstddef>
#include <optional>
#include <string_view>

#include "core/text.hpp"
#include "decompile/describe.hpp"

namespace cb::decompile::frame_code {

using describe::Va;

inline std::optional<Va> number(std::string_view s) {
    const bool minus = s.starts_with('-');
    if (minus) s.remove_prefix(1);
    const auto n = s.starts_with("0x") ? text::parse_int<Va>(s.substr(2), 16) : text::parse_int<Va>(s, 10);
    return n && minus ? std::optional<Va>(-*n) : n;
}

inline constexpr std::array<std::string_view, 8> kRegisters{"eax", "ecx", "edx", "ebx", "esp", "ebp", "esi", "edi"};

inline std::optional<std::size_t> register_of(std::string_view name) {
    static constexpr std::array<std::string_view, 4> kLow{"al", "cl", "dl", "bl"}, kHigh{"ah", "ch", "dh", "bh"};
    for (std::size_t i = 0; i < kRegisters.size(); ++i)
        if (name == kRegisters[i] || name == kRegisters[i].substr(1) || (i < 4 && (name == kLow[i] || name == kHigh[i]))) return i;
    return std::nullopt;
}

// `[ebp - 0x18]` or `[0xbffc1000]` in an operand: a place with a name of its own. (`ebp - 0x18` -> {true, -0x18})
struct Place {
    bool frame = false;
    Va at = 0;
    Va bytes = 4;
    auto operator<=>(const Place&) const = default;
    bool meets(const Place& o) const { return frame == o.frame && at < o.at + o.bytes && o.at < at + bytes; }
};

inline std::optional<Place> place_of(std::string_view operand) {
    const std::size_t open = operand.find('['), close = operand.rfind(']');
    if (open == std::string_view::npos || close == std::string_view::npos || operand.substr(0, open).find("fs:") != std::string_view::npos) return std::nullopt;
    std::string_view in = operand.substr(open + 1, close - open - 1);
    Place out;
    if (operand.starts_with("byte")) out.bytes = 1;
    else if (operand.starts_with("word")) out.bytes = 2;
    else if (operand.starts_with("qword")) out.bytes = 8;
    else if (operand.starts_with("xword") || operand.starts_with("tbyte")) out.bytes = 10;
    if (in.starts_with("ebp - ") || in.starts_with("ebp + ")) {
        const auto n = number(in.substr(6));
        if (!n) return std::nullopt;   // (an index as well)
        out.frame = true;
        out.at = in[4] == '-' ? -*n : *n;
        return out;
    }
    const auto n = number(in);
    if (!n) return std::nullopt;
    out.at = *n;
    return out;
}

inline bool only_reads(std::string_view name) {
    return name == "cmp" || name == "test" || name == "push" || name == "call" || name.starts_with("j") || name == "fld" || name == "fild" || name.starts_with("fcom") ||
           name.starts_with("fmul") || name.starts_with("fadd") || name.starts_with("fsub") || name.starts_with("fdiv") || name == "mul" || name == "div" || name == "idiv" || name == "bt";
}
inline bool only_writes(std::string_view name) { return name == "mov" || name == "pop" || name.starts_with("set") || name == "fstp" || name == "fst" || name == "fistp" || name == "fist"; }

}  // namespace cb::decompile::frame_code
