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
#include <string_view>
#include <vector>

#include "l2/ir.hpp"

namespace cb::translate::cpp17tree::native {

// Where a function stands in the text written: its name as the writer says it (`Class::member`, or the free function's) and the lines of its
// definition (1-based, inclusive).
struct Span {
    std::string name;
    std::size_t first = 0, last = 0;
};

// What a function the C++ could not be made to compile becomes: written as C in a companion unit (`as_c`), or, where C does not take it either, as the
// decompiler's own C text (`as_text`: MethodDecl::text, kept in the companion where a compiler does not read it until it is asked to). Names as Span::name.
// The program's C++ declares each of them `extern "C"` (as it does every free function once a companion exists), so what is written in C++ calls them and
// they call it.
struct Options {
    std::set<std::string> as_c, as_text;
    bool before_1998 = false;   // the C++ that Visual C++ 2 and 4 read: (T)x casts, 0, int and unsigned int, no `override`, no member templates
    int word = 8;               // the bytes of an argument a call through an untyped pointer is given: 4 in a 32-bit program
};

struct Output {
    std::string text;                      // the C++
    std::vector<std::string> declined;
    std::vector<Span> spans;               // every function body written in it, in the order written
    std::vector<Span> classes;             // every class's definition (its namespaces around it), named by its qname
    std::size_t globals_first = 0, globals_last = 0;   // the lines of the globals' definitions (one a line; 0: none)
    std::string c_text;                    // the companion C unit (empty: none is needed)
    std::vector<Span> c_spans;             // its functions written from the typed tree (the `as_c` ones the C writer takes, and those C++ declined)
    std::vector<std::string> in_c;         // the functions it holds, written as C from the typed tree
    std::vector<std::string> as_text;      // the functions it holds as the decompiler's C text
    std::vector<std::string> moved_why;    // the functions the writer itself moved to the companion (C++ would not take them): "name: why"
};

// The units' declarations as one C++17 translation unit: forward declarations, the classes (bases first), globals, prototypes, then
// every body out of line.
Output write(std::span<ir::Node* const> units, const Options& options = {});

// A line of today's C++ in the words of the C++ before 1998: `nullptr` is 0, `std::uint32_t` unsigned int, `static_cast<T>(x)` ((T)(x)). A text's and
// a character's words are left alone, and so is a comment's.
std::string before_1998(std::string_view line);

}  // namespace cb::translate::cpp17tree::native
