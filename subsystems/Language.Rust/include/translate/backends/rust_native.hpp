// translate/backends/rust_native.hpp -- Rust from the decompiler's trees: the functions of a program that was written in Rust.
//
//     const rust_native::Crate crate = rust_native::write(arena, functions, {.data = bytes_of_the_image});
//
// The decompiler gives a function as C means it: integers and pointers turn into one another, an array is its address, pieces of values are taken and
// joined by helpers (CONCAT44, SUB84). Here each expression is typed from the bottom up and every conversion is written out as Rust asks. The statements
// are the C rule set's (rust_c). Jumps that no labelled block can say become numbered blocks in a loop.
// What has no Rust form is not written: the function's `why` says what it was.
#pragma once

#include "core/arena.hpp"
#include "l2/rust_crate.hpp"

namespace cb::translate::backends::rust_native {

using rust_crate::Function, rust_crate::Crate, rust_crate::Options, rust_crate::Trees;

// `functions`: each function's name and its tree (a MethodDecl).
Crate write(Arena& arena, const Trees& functions, const Options& options = {});

}  // namespace cb::translate::backends::rust_native
