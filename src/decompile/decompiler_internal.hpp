// decompile/decompiler_internal.hpp -- what the files of decompiler*.cpp share and nothing outside them uses.
#pragma once

#include <cstdint>
#include <format>
#include <string>
#include <string_view>
#include <vector>

#include "core/json_fwd.hpp"
#include "decompile/decompiler.hpp"
#include "core/text.hpp"

namespace cb::decompile::decompiler::internal {

// Lower-case hexadecimal, no padding (`%llx`); 8 digits (`%08llx`); upper-case padded to `width` (`%0*llX`).
inline std::string hex(std::int64_t v) { return cb::text::hex(static_cast<std::uint64_t>(v)); }
inline std::string hex8(std::int64_t v) { return cb::text::hex(static_cast<std::uint64_t>(v), 8); }
inline std::string upper_hex(std::int64_t v, int width) { return cb::text::hex_upper(static_cast<std::uint64_t>(v), width); }

inline bool is_word_char(char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_'; }
inline bool is_lower_hex(char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); }

// Whether `text` holds `name` as a whole word: not part of a longer one.
bool has_word(std::string_view text, std::string_view name);

// The last `n` bytes of `text` (not starting inside a UTF-8 sequence).
std::string tail_bytes(std::string_view text, std::size_t n);

// Every `func_0x<8 hex>` of `text` that stands as a word of its own: the position of the `f`, and the 8 digits.
struct Placeholder {
    std::size_t at = 0;
    std::string digits;
};
std::vector<Placeholder> find_placeholders(std::string_view text);


}  // namespace cb::decompile::decompiler::internal
