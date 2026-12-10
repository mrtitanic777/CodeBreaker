// translate/backends/l2_kit.hpp -- what every back end that writes from L2 asks of a tree, whatever the source language: the
// pieces the whole-program writers (jmodel's Java readers, c_tree's C readers, go_emit, rust_emit) and the *_l2 emitters share
// instead of each keeping its own copy.
#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "translate/decline.hpp"
#include "translate/ir.hpp"

namespace cb::translate::backends::l2_kit {

// One file a back end writes: its path inside the program's folder, and its text.
struct File {
    std::string path;
    std::string text;
};

// Refuse what the target cannot carry: a Decline with the reason.
[[noreturn]] void decline(const std::string& why);

// ---- types
const ir::ClassType* class_type_of(const ir::TypeP& type);   // nullptr for any other type
const ir::PrimType* prim_of(const ir::TypeP& type);          // nullptr for any other type
bool is_void(const ir::TypeP& type);                         // void, or no type at all
bool is_string(const ir::TypeP& type);                       // java.lang.String or System.String

// ---- names
// A qualified name as one identifier: every character that is not a letter, digit or underscore becomes an underscore.
std::string sanitized(const std::string& qname);
// The library's exceptions, each with the one it extends ("" for a root), for back ends that write them as classes of their own so
// that a catch tells them apart; and whether `qname` is one of them.
const std::vector<std::pair<std::string, std::string>>& library_exceptions();
bool is_exception_name(const std::string& qname);

// The expression inside any parentheses.
const ir::Node* strip_paren(const ir::Node* node);
// Whether a declaration's modifiers hold `mod` ("static", "private" ...).
bool has_mod(const std::vector<std::string>& mods, std::string_view mod);

// ---- literals
// A double-quoted literal of UTF-8 text: backslash, quote, \n, \r and \t escaped, any other control character (below 0x20, and
// 0x7F) as `control` spells it, every other character as it is. A Decline for text that is not valid UTF-8 or holds a lone
// surrogate.
std::string utf8_quoted(std::string_view utf8, const std::function<std::string(std::uint32_t)>& control);
// A double-quoted literal holding exactly these bytes, after `prefix` (`b` for Rust's byte strings). The front end keeps a C
// string's bytes one to a character (latin-1, as UTF-8), so each character is read back as a byte; one that is not printable
// ASCII is written \xNN. A Decline for a character above 0xFF.
std::string byte_quoted(std::string_view latin1, std::string_view prefix = {});
// The shortest decimal text that reads back as the same double (or float, `single`), with a point or an exponent.
std::string shortest_float(double value, bool single);

}  // namespace cb::translate::backends::l2_kit
