// translate/frontends/swift/parser.hpp -- Swift source to its syntax tree.
//
//     Arena arena;
//     const Body file = swift::parse(arena, "print(\"hi\")", "main.swift");
//
// Reads the language as Swift 5 writes it. Not read yet, and said so: conditional compilation (`#if`), macros, operators and
// precedences a program declares, key paths, regular expressions, `if` and `switch` used as values.
#pragma once

#include <string_view>

#include "core/arena.hpp"
#include "translate/frontends/swift/syntax.hpp"

namespace cb::translate::frontends::swift {

// The statements and declarations of a file, in order. Throws ParseError ("file:line:column: message") at what it cannot read.
Body parse(Arena& arena, std::string_view source, std::string_view file);

}  // namespace cb::translate::frontends::swift
