// translate/backends/go.hpp -- the translator's Go back end: ONE emitter for every source language, the source language's rules chosen by the unit's
// language (Unit.lang), as the C++17 back end's are (docs/design/translator.md "Back ends"; docs/design/languages.md, part 1).
//
// The emitter is go_emit.hpp: the forms of Go (names, literals, precedence) and its toolchain (go.mod, the runtime package beside the program, gofmt,
// `go build`). A rule set says what one source language's semantics are in Go, writes the program's text with the emitter and names the runtime it needs:
//
//   java    go_java.hpp: classes as interfaces, structs and constructor functions; jrt (UTF-16 strings, collections in Java's order, exceptions as panics);
//           a unit that says no language is Java's, as in the C++17 back end
//   c       go_c.hpp: C's integers (every width wraps as Go's fixed-width ones do), structs, arrays, pointers (a pointer to one object is `*T`; one that is
//           indexed or stepped is a slice), printf through the runtime crt. Unions, pointer casts, and what Go has no word for are refused with the reason.
//   (csharp, python, cpp: a place, and a Decline naming it until their rules are written)
//
//     Arena arena;  std::vector<ir::Node*> units = ...;               // Unit nodes of one program, from any front end
//     std::string go = go::program(arena, units, "Main");             // the program's Go text (units are lowered in place)
//     go::Built b = go::build(arena, units, out_dir);                 // ... and compiled with go build
#pragma once

#include <chrono>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "core/arena.hpp"
#include "translate/backends/go_emit.hpp"
#include "translate/ir.hpp"

namespace cb::translate::backends::go {

namespace ir = cb::translate::ir;

using Decline = go_emit::Decline;
using Built = go_emit::Built;
using go_emit::find_go;

// The source language a program's units are in: the units' `lang`, else the target a C or C++ front end recorded, else Java (a unit that says
// none is Java's). Units of two languages are one program no back end writes: a Decline.
std::string source_language(std::span<ir::Node* const> units);

// The languages that have a rule set here, in the order a list shows them.
std::span<const std::string_view> rule_sets();

struct BuildOptions {
    std::filesystem::path runtime_dir;               // empty: the rule set's own folder under config/translate/runtime
    std::optional<std::filesystem::path> compiler;   // empty: find_go()
    std::string main;                                // the main class (Java) or function; empty: the only one
    std::chrono::seconds timeout{600};
};

// The Go program of the units: its module, text and runtime. Throws Decline.
go_emit::Package package(Arena& arena, std::span<ir::Node* const> units, const BuildOptions& options = {});

// The Go text of the whole program (what package() holds as `text`).
std::string program(Arena& arena, std::span<ir::Node* const> units, const std::string& main = {});

// Write the program under `out` (program.go, go.mod and the runtime beside it) and build it into out/program.exe. A decline is a Built with no exe.
Built build(Arena& arena, std::span<ir::Node* const> units, const std::filesystem::path& out, const BuildOptions& options = {});

}  // namespace cb::translate::backends::go
