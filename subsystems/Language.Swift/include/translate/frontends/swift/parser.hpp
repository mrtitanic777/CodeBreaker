// translate/frontends/swift/parser.hpp -- Swift source to its syntax tree.
//
//     Arena arena;
//     const Body file = swift::parse(arena, "print(\"hi\")", "main.swift");
//
// Reads the language as Swift 5 writes it. What `#if` leaves out of a 32-bit Windows program is not in the tree, and a key path is the
// closure that reads it. Not read yet, and said so: macros and regular expressions.
#pragma once

#include <string_view>
#include <vector>

#include "core/arena.hpp"
#include "translate/frontends/swift/syntax.hpp"

namespace cb::translate::frontends::swift {

// The statements and declarations of a file, in order. Throws ParseError ("file:line:column: message") at what it cannot read.
Body parse(Arena& arena, std::string_view source, std::string_view file);

// The same with the types declared inside functions: `types` has each of them, and they stand in the functions too.
Body parse(Arena& arena, std::string_view source, std::string_view file, std::vector<const Decl*>& types);

}  // namespace cb::translate::frontends::swift
