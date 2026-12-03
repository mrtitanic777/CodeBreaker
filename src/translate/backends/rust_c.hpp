// translate/backends/rust_c.hpp -- the Rust back end's rule set for C (docs/design/languages.md, part 1; rust.hpp picks it for a unit of the C front end).
//
// A whole C program from L2 -- what the clang front end lowers, or the decompiler's L2, which is C-like: fixed-width integers, structs, unions, arrays,
// pointers, gotos -- as one Rust source file on the runtime config/translate/runtime/rust_c/crt.rs (which the program includes by path), in the faithful tier
// of the design's table: Rust holds what C does, in `unsafe`, so nothing has to be refused for want of a memory model.
//
//   * C's integers are Rust's fixed-width ones (the target's `char` is i8 or u8 as the unit says, `long` the width it has there), with wrapping arithmetic
//     as C's under -fwrapv (`wrapping_add`, `wrapping_shl` ...); the front end has made every promotion and conversion explicit, so an operation is written
//     on equal types; `as` is C's cast; a comparison or `!` gives an int (`as i32`) where a number is wanted and a bool where a condition is;
//   * a struct is a `#[repr(C)]` struct, a union a `#[repr(C)]` union, an array a Rust array, all `Copy` as C's are; a pointer is `*mut T`: `p->f` is `(*p).f`,
//     `p + n` is `p.offset(n)`, `&x` is `addr_of_mut!(x)`, an array decays by `addr_of_mut!(a) as *mut T`, NULL is `null_mut()`, a pointer cast is `as`;
//   * every function is an `unsafe fn`, a global a `static mut`; `malloc`/`free`, `printf` (`crt::printf(b"...", &[crt::Arg::from(x), ...])`), string.h and
//     math.h are the runtime's and Rust's own; the C `main` is `main_`, and Rust's main exits with its result;
//   * assignments and `?:` and `i++` in expressions are blocks and ifs (Rust's are expressions); a loop is `while` or `loop` under a label, `continue`
//     leaves a labelled block so a `for` still runs its update, a switch is a block whose `break` leaves it and whose cases run from the matched one on
//     (fall-through as in C), a goto to a later label leaves a labelled block and a goto to an earlier one continues a labelled loop.
//
// What it does not write is a `Decline`: bit-fields, long double, a null function pointer, variadic functions of the program's own, library functions the
// runtime has no word for, a goto that is both forward and backward to one label, or whose block would hide a declaration used after it, a for loop with a
// continue inside a switch of a different loop it cannot name.
//
// The text is warning-free for rustc but for the lints a translation of C legitimately trips (unused and dead items, C's names), allowed at the top.
//
//     Arena arena;  std::vector<ir::Node*> units = ...;                 // Unit nodes, as the clang front end makes them
//     rust_emit::Package p = rust_c::package(arena, units);             // the Rust text and the runtime to build it with
#pragma once

#include <filesystem>
#include <span>
#include <string>

#include "core/arena.hpp"
#include "translate/backends/rust_emit.hpp"
#include "translate/ir.hpp"

namespace cb::translate::backends::rust_c {

namespace ir = cb::translate::ir;

using rust_emit::Decline;

// The folder of the C runtime (crt.rs) in the checkout this program belongs to.
std::filesystem::path default_runtime_dir();

// The program as Rust: its text and crt.rs. `main` names the function that runs first (empty: `main`). Throws Decline.
rust_emit::Package package(Arena& arena, std::span<ir::Node* const> units, const std::string& main = {}, const std::filesystem::path& runtime_dir = {});

// The Rust text of the whole program.
std::string program(Arena& arena, std::span<ir::Node* const> units, const std::string& main = {});

}  // namespace cb::translate::backends::rust_c
