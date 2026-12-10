// core/ascii.hpp -- ASCII character tests (word, digit, hexadecimal) small enough to inline, kept out of core/text.hpp so a change here does not
// recompile everything that includes the string helpers.
#pragma once

namespace cb::text {

// Is `c` a letter, a digit or an underscore, [A-Za-z0-9_]? ASCII only: every byte of 0x80 and above is false, whatever the locale.
constexpr bool is_word(char c) {
    return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
}

// Is `c` a decimal digit, [0-9]?
constexpr bool is_digit(char c) { return c >= '0' && c <= '9'; }
// Is `c` a hexadecimal digit of either case, [0-9a-fA-F]? `is_lower_hex` takes only the lower-case letters, [0-9a-f] (the form listings and Capstone write).
constexpr bool is_hex_digit(char c) { return is_digit(c) || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'); }
constexpr bool is_lower_hex(char c) { return is_digit(c) || (c >= 'a' && c <= 'f'); }

}  // namespace cb::text
