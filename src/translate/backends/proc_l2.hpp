// translate/backends/proc_l2.hpp -- the procedural back ends of docs/EMIT_ALL_LANGUAGES.md part 4.7: Fortran, Ada and Zig, written from the static, class-free
// part of L2 (the program a C file lowers to through rules/c_csharp, or a Java/C# class that holds only static members).
//
//     std::vector<proc_l2::File> out = proc_l2::files(units, proc_l2::Dialect::Zig);      // app.f90, app.adb or app.zig; throws Decline
//
// The three share one emitter because the program they can say is the same: one module of functions and variables, the integer types (and Zig's unsigned ones), booleans,
// `if`/`while`/`for`/`do`/`switch`, calls, recursion, and text written with `print`. What each says its own way:
//   Fortran 2008  `program app` with `contains`; `integer(4)`, `recursive function ... result(r_)`, `value` arguments, `do while`/`exit`/`cycle`, `select case`, `iand`/`ior`/`ieor`,
//                 `mod`, `write(*,'(A)')` with an `cb_i` helper to turn an integer into text. Built with `gfortran -fwrapv` (integers wrap as the source's do).
//   Ada 2012      `procedure App is`, `Integer`/`Long_Long_Integer`, nested subprograms with forward declarations, `rem`, `and then`/`or else`, `case ... when others`, an `Img` helper
//                 for `Put_Line`. Built with `gnatmake -gnatp -fwrapv` (checks suppressed: arithmetic wraps).
//   Zig           `fn`, `i32`/`u8`..., `+%`/`-%`/`*%` (wrapping), `@divTrunc`/`@rem`, `while (c) : (update)` (so `continue` runs the update), `switch ... else`, text through
//                 `std.debug.print` with a format string built from the parts (it writes to the error stream: the adapter reads it from there).
//
// What they decline, each with its reason: classes, structs, arrays, strings held in variables, characters, floating-point numbers, enumerations, generics, shifts, `goto`, a
// `continue` the dialect cannot say (Ada has none; Fortran and Ada skip the update of a `for`), a `&&` or `||` whose right side has effects (Fortran does not short-circuit), a
// narrowing conversion (Fortran and Ada do not wrap it), unsigned integers (Fortran and Ada), the library members outside a small table.
//
// Proof: gfortran and GNAT (toolchains/msys2/mingw64) and Zig (toolchains/zig) build the files and the adapters run them (`translate conform --backends fortran,ada,zig`).
#pragma once

#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "core/error.hpp"
#include "translate/ir.hpp"

namespace cb::translate::backends::proc_l2 {

namespace ir = cb::translate::ir;

enum class Dialect { Fortran, Ada, Zig };

class Decline : public Error {
public:
    explicit Decline(const std::string& why) : Error(why) {}
    CB_ERROR_BOILERPLATE(Decline)
};

struct File {
    std::string path;
    std::string text;
};

// The files of the program `units` in `dialect`: `app.f90`, `app.adb` or `app.zig`. Throws Decline.
std::vector<File> files(std::span<ir::Node* const> units, Dialect dialect);

// The compilers: gfortran.exe and gnatmake.exe (CB_GFORTRAN, CB_GNATMAKE, the project's toolchains/msys2/mingw64/bin, the PATH), zig.exe (CB_ZIG, toolchains/zig). Nothing when absent.
std::optional<std::filesystem::path> find_gfortran();
std::optional<std::filesystem::path> find_gnatmake();
std::optional<std::filesystem::path> find_zig();

}  // namespace cb::translate::backends::proc_l2
