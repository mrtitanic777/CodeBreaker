// translate/backends/cpp17_tree/native.hpp -- the C++17 back end's rule set for a native program's C++: a unit whose language is "cpp",
// made by a decompiler from a binary the C++ compiler built (decompile/cpp_l2), written as the C++17 source it was.
//
//     const native::Output out = native::write(units);       // units: Unit nodes, lang "cpp"
//     out.text                the whole program as one translation unit
//     out.declined            what has no C++ form yet (a node kind this rule set does not write), each as "where: what"
//
// What a unit of this language holds (the class model lives in L2; every back end may read it):
//   Unit.types      in source order: ClassDecl, MethodDecl (kind "function": a free function), FieldDecl (a global variable; its
//                   initialiser is the value the program starts with)
//   ClassDecl       name (the leaf), qname (`ns::Leaf`), kind "class" or "struct", extends (the primary base, a ClassType by qname),
//                   implements (the other bases, in the order the table of each is laid out), members (FieldDecl and MethodDecl)
//   FieldDecl       a data member (sym kind Field); a padding member has the flag "pad" on its symbol and an array type
//   MethodDecl      kind "method", "ctor" or "dtor"; mods say "virtual", "override", "pure" (`= 0`); params do not include the object;
//                   a ctor's body may start with CtorCall statements (kind "super": a base's constructor, written in the initialiser
//                   list); `This` is the object; Select{This, field} is `this->field`
//   Call            target set and sym a method: `target->method(args)`; form Virtual: the call is through the table (written as a
//                   member call when the object's class is known: sym.owner)
//   New             sym a constructor (owner: the class), args; `outer` set: placement new at that address
//   Lit             a string value is a C string literal; text, where present, is how the number is spelled
// The decompiler's own scalar types (int4, uint8, xunknown4, float8 ...) are written as the standard ones (std::int32_t ...).
#pragma once

#include <set>
#include <span>
#include <string>
#include <vector>

#include "translate/ir.hpp"

namespace cb::translate::cpp17tree::native {

// Where a function stands in the text written: its name as the writer says it (`Class::member`, or the free function's), the lines of its
// definition (1-based, inclusive), and whether it is written in its typed form or as the stub (see Options).
struct Span {
    std::string name;
    std::size_t first = 0, last = 0;
    bool stub = false;
};

struct Output {
    std::string text;
    std::vector<std::string> declined;
    std::vector<Span> spans;   // every function body, in the order written
};

// A function the typed tree could not make compile is written as a stub: its signature, the decompiler's C of it (MethodDecl::text) in a comment, and a
// body that stops (std::abort). `stubs` names them as Span::name does. The function stays in the program, with its place and its prototype.
struct Options {
    std::set<std::string> stubs;
};

// The units' declarations as one C++17 translation unit: forward declarations, the classes (bases first), globals, prototypes, then
// every body out of line.
Output write(std::span<ir::Node* const> units, const Options& options = {});

}  // namespace cb::translate::cpp17tree::native
