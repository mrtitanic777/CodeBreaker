// translate/backends/rust_emit.hpp -- the Rust emitter: what writing Rust means, whatever language the program came from.
//
// The Rust back end (rust.hpp) is one emitter and a rule set per source language (docs/design/translator.md "Back ends"; docs/design/languages.md, part 1). This is
// the emitter's half: the forms of Rust (the keywords that cannot be names, string and number literals, labels, the four-space indent) and the toolchain
// (finding rustc, writing a program and its runtime file, rustfmt, rustc). A rule set (rust_java, rust_c) says what its source language's integers, strings,
// pointers and library mean in Rust and writes the program's text with these.
#pragma once

#include <chrono>
#include <cstddef>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "translate/backends/cpp03.hpp"

namespace cb::translate::backends::rust_emit {

// A program the Rust back end does not write (the reason says why). It is cpp03's: the back ends share what they decline.
using cpp03::Decline;

// ---- names
bool is_keyword(std::string_view word);            // a word Rust reserves (strict, reserved and 2021's)
std::string member_ident(std::string_view name);   // a field's or method's name: `$` becomes `_`, a keyword gets a trailing `_`
// A loop or block label (`'name`, written without the quote): it never is a keyword or `static`, whatever the source called it (`loop`, `block`, `static`).
std::string label(std::string_view source_name);

// ---- literals
std::string rs_string(std::string_view utf8);      // a Rust string literal for UTF-8 text; a Decline for text Rust cannot hold
std::string rs_bytes(std::string_view bytes);      // a byte string literal b"..." holding exactly these bytes
std::string float_text(double value, bool single); // the shortest text that reads back, with a point or exponent; an f32 with its suffix

// ---- layout
std::string join(const std::vector<std::string>& parts, std::string_view sep = ", ");
std::string indent_of(std::size_t depth);          // rustfmt's: four spaces a level

// ---- the toolchain
// rustc: CB_RUSTC, else the PATH, else ~/.cargo/bin; nullopt when there is none. rustfmt is found beside it.
std::optional<std::filesystem::path> find_rustc();
std::optional<std::filesystem::path> find_rustfmt();

// A Rust program as the files rustc is given: program.rs, and the runtime file beside it (out/runtime/<runtime_file>, which the program includes by path).
struct Package {
    std::string text;                                // program.rs
    std::filesystem::path runtime_dir;               // where the runtime file is
    std::string runtime_file;                        // "jrt.rs"; empty: the program needs none
};

struct BuildOptions {
    std::optional<std::filesystem::path> compiler;   // empty: find_rustc()
    bool deny_warnings = false;                      // `-D warnings` where the rule set promises warning-free text (else `-A warnings`)
    bool format = true;                              // run rustfmt over program.rs first (a failure is no matter)
    std::chrono::seconds timeout{600};
};

// What building gave: the executable, or why not (the compiler's first error).
struct Built {
    std::optional<std::filesystem::path> exe;
    std::string why;
};

// Write the package under `out` (program.rs, runtime/), format it and compile out/program.exe. CB_RUST_KEEP names a folder to leave a copy of the text and
// the compiler's log in.
Built build(const Package& package, const std::filesystem::path& out, const BuildOptions& options = {});

}  // namespace cb::translate::backends::rust_emit
