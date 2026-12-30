// The functions of the C library that 32-bit code does where they are called (/Oi, #pragma intrinsic).
#pragma once

#include <cstdint>
#include <optional>

#include "build/front/declarations.hpp"

namespace cb::build::front {

enum class LibraryFunction : std::uint8_t { Strlen, Strcpy, Strcat, Strcmp, Memcpy, Memset, Memcmp, Abs, RotateLeft, RotateRight };

// Which one `called` is, by its name and by a declaration as the library's.
std::optional<LibraryFunction> library_function(const FunctionDeclaration& called);

// Those that the optimizing generator has operators for.
constexpr bool is_operator(LibraryFunction f) { return f >= LibraryFunction::Abs; }

}  // namespace cb::build::front
