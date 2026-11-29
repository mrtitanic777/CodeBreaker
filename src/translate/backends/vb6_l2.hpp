// translate/backends/vb6_l2.hpp -- the Visual Basic 6 back end for L2: a C program (through rules/c_csharp) or a C# one that stays inside what VB6 has, written as VB6
// source (docs/EMIT_ALL_LANGUAGES.md, part 4.3).
//
//     std::vector<vb6_l2::File> out = vb6_l2::files(units);       // Program.vbp, Module1.bas, one Type each in it, CbRt.bas (console output); throws Decline
//
// VB6 is a much smaller language than anything else CodeBreaker writes: no inheritance, no constructors with arguments, no generics, no lambdas, no try/catch (On
// Error), no operator overloading, no unsigned integers, no 64-bit integer, no shifts, no `continue`. What survives is the procedural core and plain value types:
// the static members of one class as the functions and the module-level variables of a module, structs as `Type`, `Long` (32-bit) `Integer` (16-bit) `Byte`
// `Boolean` `Single` `Double` `String`, dynamic and fixed arrays (the lower bound written as 0), If/ElseIf, Select Case, While/Do loops, `Exit`, Goto and labels,
// string concatenation, `\\` and `Mod`, ByRef parameters. Integer overflow is VB6's checked (error 6) unless the project's "Remove Integer Overflow Checks" option is set,
// which the project file written here sets, so the arithmetic wraps as the source's does.
//
// Not proved by running: there is no VB6 compiler here. The proof is golden text (testdata/vb6) and the refusals' reasons; `translate conform --backends vb6` builds and
// runs the same output where Visual Basic 6 (VB6.EXE, from Visual Studio 6.0 / the VB6 Enterprise or Professional edition, Service Pack 6) is installed (CB_VB6, or
// C:/Program Files (x86)/Microsoft Visual Studio/VB98/VB6.EXE), and says "skipped" otherwise.
//
// What it declines, each with its reason: classes (other than the one holding the static members), interfaces, enums with data, inheritance, constructors, properties, generics,
// lambdas, exceptions, 64-bit and unsigned integers (except Byte), shifts, `continue`, labelled jumps, a switch that falls through, strings used as characters beyond Asc/Chr,
// a library member outside Console.Write/WriteLine, String.Length/Substring and Math.Abs, text that is not ASCII.
#pragma once

#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "core/error.hpp"
#include "translate/ir.hpp"

namespace cb::translate::backends::vb6_l2 {

namespace ir = cb::translate::ir;

class Decline : public Error {
public:
    explicit Decline(const std::string& why) : Error(why) {}
    CB_ERROR_BOILERPLATE(Decline)
};

struct File {
    std::string path;
    std::string text;
};

// The files of the program `units` (Unit nodes of lang "csharp"; a C program is restated by rules/c_csharp first). Throws Decline.
std::vector<File> files(std::span<ir::Node* const> units);

// VB6.EXE: CB_VB6, else the usual install folders. Nothing when it is not there.
std::optional<std::filesystem::path> find_vb6();

}  // namespace cb::translate::backends::vb6_l2
