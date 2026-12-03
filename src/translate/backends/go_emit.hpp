// translate/backends/go_emit.hpp -- the Go emitter: what writing Go means, whatever language the program came from.
//
// The Go back end (go.hpp) is one emitter and a rule set per source language (docs/design/translator.md, "Back ends"; docs/design/languages.md, part 1). This is
// the emitter's half: the forms of Go (names and the keywords that cannot be names, string and number literals, how tightly Go's operators bind, the
// tab indent) and the toolchain (finding go, writing a program's package and its runtime beside it, gofmt, `go build`). A rule set (go_java, go_c) says
// what its source language's integers, strings, pointers and library mean in Go and writes the program's text with these.
#pragma once

#include <chrono>
#include <cstddef>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "translate/backends/cpp03.hpp"

namespace cb::translate::backends::go_emit {

// A program the Go back end does not write (the reason says why). It is cpp03's: the back ends share what they decline.
using cpp03::Decline;

// How tightly Go's operators bind: an operand looser than its operator is parenthesised (`wrap`).
inline constexpr int kLow = 0, kOr = 1, kAnd = 2, kCmp = 3, kAdd = 4, kMul = 5, kUnary = 6, kAtom = 7;
std::string wrap(const std::string& text, int prec, int min_prec);

// ---- names
std::string ident(std::string_view name);          // a local's name as a Go one (keywords and predeclared names get a trailing `_`)
std::string field_ident(std::string_view name);    // a field's name (only keywords get a trailing `_`)
std::string capital(std::string_view name);        // a method's name: first letter upper case
std::string type_name(std::string_view name);      // a type's name from a source type's (any character Go cannot use becomes `_`)

// ---- literals
std::string go_string(std::string_view utf8);      // a Go string literal for UTF-8 text; a Decline for text Go cannot hold
std::string go_bytes(std::string_view bytes);      // a Go string literal holding exactly these bytes (\xNN for each that is not printable ASCII)
std::string float_text(double value, bool single); // the shortest text that reads back, with a point or exponent

// ---- layout
std::string join(const std::vector<std::string>& parts, std::string_view sep = ", ");
std::string indent_of(std::size_t depth);          // gofmt's: one tab a level

// ---- the toolchain
// go: CB_GO, else the PATH, else C:/Program Files/Go/bin or /usr/local/go/bin; nullopt when there is none.
std::optional<std::filesystem::path> find_go();

// A Go program as the files of its module: the module's name, `program.go` and the runtime package beside it (`runtime_dir`'s .go files, in
// out/<runtime_package>/, which the program imports as `<module>/<runtime_package>`).
struct Package {
    std::string module;                              // go.mod's: "javaprog"
    std::string text;                                // program.go
    std::string runtime_package;                     // the folder the runtime is copied to: "jrt"
    std::filesystem::path runtime_dir;               // where its .go files are
};

struct BuildOptions {
    std::optional<std::filesystem::path> compiler;   // empty: find_go()
    std::chrono::seconds timeout{600};
};

// What building gave: the executable, or why not (the compiler's first error).
struct Built {
    std::optional<std::filesystem::path> exe;
    std::string why;
};

// Write the package under `out` (program.go, go.mod and the runtime folder), gofmt it and build out/program.exe. CB_GO_KEEP names a folder to leave
// a copy of the Go text and the compiler's log in, for reading what was written.
Built build(const Package& package, const std::filesystem::path& out, const BuildOptions& options = {});

}  // namespace cb::translate::backends::go_emit
