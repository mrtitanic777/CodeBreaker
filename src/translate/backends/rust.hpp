// translate/backends/rust.hpp -- the translator's Rust back end: ONE emitter for every source language, the source language's rules chosen by the unit's
// language (Unit.lang), as the C++17 and Go back ends' are (docs/design/translator.md "Back ends"; docs/design/languages.md, part 1).
//
// The emitter is rust_emit.hpp: the forms of Rust (keywords, labels, literals, indent) and its toolchain (the runtime file beside the program, rustfmt,
// rustc). A rule set says what one source language's semantics are in Rust, writes the program's text with the emitter and names the runtime it needs:
//
//   java    rust_java.hpp: classes as traits over data structs, references as `Option<&'static T>` on the runtime jrt.rs, wrapping arithmetic, exceptions as unwinds;
//           a unit that says no language is Java's, as in the C++17 back end
//   c       rust_c.hpp: C in `unsafe` over raw pointers on the runtime crt.rs: unions, pointer casts and gotos included; warning-free but for the lints
//           a translation of C trips by nature (allowed at the top)
//   (csharp, python, cpp: a place, and a Decline naming it until their rules are written)
//
//     Arena arena;  std::vector<ir::Node*> units = ...;               // Unit nodes of one program, from any front end
//     std::string rs = rust::program(arena, units, "Main");           // the program's Rust text (units are lowered in place)
//     rust::Built b = rust::build(arena, units, out_dir);             // ... and compiled with rustc
#pragma once

#include <chrono>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>

#include "core/arena.hpp"
#include "translate/backends/rust_emit.hpp"
#include "translate/ir.hpp"

namespace cb::translate::backends::rust {

namespace ir = cb::translate::ir;

using Decline = rust_emit::Decline;
using Built = rust_emit::Built;
using rust_emit::find_rustc;

// The source language a program's units are in: the units' `lang`, else the target a C or C++ front end recorded, else Java (a unit that says none is
// Java's). Units of two languages are one program no back end writes: a Decline.
std::string source_language(std::span<ir::Node* const> units);

// The languages that have a rule set here, in the order a list shows them.
std::span<const std::string_view> rule_sets();

struct BuildOptions {
    std::filesystem::path runtime_dir;               // empty: the rule set's own folder under config/translate/runtime
    std::optional<std::filesystem::path> compiler;   // empty: find_rustc()
    std::string main;                                // the main class (Java) or function; empty: the only one
    bool deny_warnings = false;                      // build with `-D warnings`: set for the rule sets that promise warning-free text (c)
    std::chrono::seconds timeout{600};
};

// The Rust program of the units: its text and runtime file. Throws Decline.
rust_emit::Package package(Arena& arena, std::span<ir::Node* const> units, const BuildOptions& options = {});

// The Rust text of the whole program.
std::string program(Arena& arena, std::span<ir::Node* const> units, const std::string& main = {});

// Write the program under `out` (program.rs, runtime/) and build it into out/program.exe. A decline is a Built with no exe.
Built build(Arena& arena, std::span<ir::Node* const> units, const std::filesystem::path& out, const BuildOptions& options = {});

}  // namespace cb::translate::backends::rust
