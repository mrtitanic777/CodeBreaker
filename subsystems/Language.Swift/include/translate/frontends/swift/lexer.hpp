// translate/frontends/swift/lexer.hpp -- a Swift file as tokens.
#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "translate/frontends/swift/syntax.hpp"

namespace cb::translate::frontends::swift {

enum class TokenKind : std::uint8_t { End, Word, Integer, Float, String, Operator, Mark };

struct Token;
struct Interpolation { std::vector<Token> tokens; };   // what is between `\(` and `)`, its own End last

struct Token {
    TokenKind kind = TokenKind::End;
    std::string text;              // a word, operator or mark (`(`, `,`, `.`, `=`, `->` ...)
    Position at;
    bool on_new_line = false;      // the first of its line
    bool quoted = false;           // a word in backquotes: never a keyword
    bool touches_left = false, touches_right = false;   // no space there: how Swift tells `-x`, `x - y` and `x!` apart
    std::uint64_t integer = 0;
    double floating = 0;
    std::vector<std::variant<std::string, Interpolation>> parts;   // a string's
};

// The tokens of `source`, an End last. Throws ParseError ("file:line:column: message") where the text is not Swift.
std::vector<Token> tokens(std::string_view source, std::string_view file);

// The same without what a `#if` leaves out of the program that is built (conditional.cpp).
std::vector<Token> for_this_build(std::vector<Token> list, std::string_view file);

[[noreturn]] void syntax_error(std::string_view file, Position at, const std::string& message);

}  // namespace cb::translate::frontends::swift
