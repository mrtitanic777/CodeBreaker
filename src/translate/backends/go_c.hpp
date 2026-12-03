// translate/backends/go_c.hpp -- the Go back end's rule set for C (docs/design/languages.md, part 1; go.hpp picks it for a unit of the C front end).
//
// A whole C program from L2 -- what the clang front end lowers, or the decompiler's L2, which is C-like: fixed-width integers, structs, arrays, pointers,
// gotos -- as one Go source file on the runtime config/translate/runtime/go_c (package crt, imported as `cprog/crt`):
//
//   * C's integers are Go's fixed-width ones (int8 .. uint64; the target's `char` is int8 or uint8 as the unit says, `long` the width it has there), whose
//     arithmetic wraps as C's does under -fwrapv; the front end has made every promotion and conversion explicit, so an operation is written on equal types;
//     a comparison or `!` gives an int (crt.B2I) where a number is wanted and a bool where a condition is;
//   * a struct is a Go struct (copied on assignment, as C's are), an array a Go array (`[8]int32`, `[3][3]int32`: a value that decays to a slice where C
//     decays it to a pointer);
//   * a pointer is `*T` where it points at one object (`p->f`, `*p`, `&x`, NULL), and a slice `[]T` where it is indexed, stepped or compared by position
//     (`p[i]` is a slice's, `p + n` is `p[n:]`, `p++` is `p = p[1:]`): the back end reads every use of every pointer variable, field, parameter and result,
//     joins the ones values pass between, and gives each such group one form; `malloc(sizeof(T))` is `new(T)` and `malloc(n * sizeof(T))` a `make([]T, n)`,
//     `free` forgets, a string literal is the slice crt.CStr makes of its bytes (NUL last), and `printf` is crt.Printf, formatting as C does;
//   * a loop, switch (a case that falls through says `fallthrough`), goto and label are Go's own; `x = y = 0`, `a ? b : c`, `i++` inside an expression and a
//     comma are closures called where they stand; the C `main` is the function `main_` and the Go main exits with its result.
//
// What it does not write is a `Decline`: unions and bit-fields (Go has no unions, and a byte-array model of one is not written), a pointer cast to another
// type (byte views of an object), pointers to pointers, pointer arithmetic that goes backwards or is subtracted, a pointer to one variable that is also
// indexed, long double, variadic functions of the program's own, library functions the runtime has no word for, a goto that jumps over a declaration, a for
// loop with several updates that depend on each other.
//
//     Arena arena;  std::vector<ir::Node*> units = ...;                 // Unit nodes, as the clang front end makes them
//     go_emit::Package p = go_c::package(arena, units);                 // the Go text, the module and the runtime to build it with
#pragma once

#include <filesystem>
#include <span>
#include <string>

#include "core/arena.hpp"
#include "translate/backends/go_emit.hpp"
#include "translate/ir.hpp"

namespace cb::translate::backends::go_c {

namespace ir = cb::translate::ir;

using go_emit::Decline;

// The folder of the C runtime (crt.go) in the checkout this program belongs to.
std::filesystem::path default_runtime_dir();

// The program as a Go module (`cprog`): its text, and crt.go beside it. `main` names the function that runs first (empty: `main`). Throws Decline.
go_emit::Package package(Arena& arena, std::span<ir::Node* const> units, const std::string& main = {}, const std::filesystem::path& runtime_dir = {});

// The Go text of the whole program.
std::string program(Arena& arena, std::span<ir::Node* const> units, const std::string& main = {});

}  // namespace cb::translate::backends::go_c
