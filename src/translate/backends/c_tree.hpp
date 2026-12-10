// translate/backends/c_tree.hpp -- reading a C program's L2 tree, for the back ends that write whole C programs in another
// language (go_c, rust_c): the C types' questions, NULL, and the C library functions their runtimes know.
#pragma once

#include <string_view>

#include "translate/backends/l2_kit.hpp"

namespace cb::translate::backends::c_tree {

using l2_kit::strip_paren, l2_kit::has_mod;

const ir::PtrType* as_ptr(const ir::TypeP& type);
const ir::ArrayType* as_array(const ir::TypeP& type);
const ir::PrimType* as_prim(const ir::TypeP& type);
bool is_ptr(const ir::TypeP& type);
bool is_array(const ir::TypeP& type);
bool is_bool(const ir::TypeP& type);
bool is_float(const ir::TypeP& type);
bool is_integer(const ir::TypeP& type);                     // a primitive that is neither bool nor floating
bool is_signed(const ir::TypeP& type, bool char_signed);   // a plain char as the unit's target says
unsigned bits_of(const ir::TypeP& type);                   // an integer type's width (long as the unit's target says)
bool is_null(const ir::Node* node);                        // NULL: the null literal, or an integer constant 0 as a pointer

// Library functions the runtimes know (`printf`, `malloc` ...); the name is what the front end gives the Call's symbol.
enum class Lib { None, Printf, Puts, Putchar, Malloc, Calloc, Free, Strlen, Strcmp, Strcpy, Memset, Memcpy, Abs, Math1, Math2, Exit, Atoi };
Lib lib_of(std::string_view name);

}  // namespace cb::translate::backends::c_tree
