// recompile/standalone.hpp -- one Xbox 360 function, or a few files of a program, on their own: `codebreaker recompile`.
//
//     const standalone::One one = standalone::write_one(0x82060088, bytes, 0x100, translate, decode);
//     one.text                                     // #include "ppc_recomp_shared.h", the callees' declarations, the function
//     standalone::check_compiles(folder, {"f.cpp"}, env)
//
// What the `recompile` command writes is what `recompile-project --translator pcode` writes: the p-code translator's C++ on the
// context the Xbox 360 runtime uses (`ppc_context.h`, kept in the XenonRecomp fork), by the one function writer (recompile/emit). This
// module is the part the project does not need: a function by itself, without analysing its image (the analysis names every function
// and finds every switch table; here the caller gives the bytes and the address), a trap for a word the translator declines (a
// project stops there), and compiling the output on its own to see that it builds.
//
// Nothing here knows how an image is read: the caller gives the bytes.
#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "core/bytes.hpp"
#include "recompile/driver.hpp"
#include "recompile/emit.hpp"

namespace cb::recompile::standalone {

// What the translator did with the instructions it was asked for.
struct Counts {
    std::size_t instructions = 0;
    std::size_t translated = 0;
    std::size_t declined = 0;    // written as a trap
};

// `inner`, except that a word it declines is `__builtin_trap();` (with the instruction in a comment): the program stops there when it
// reaches it, never runs a wrong translation. What was asked is counted into `counts`. `decode` names the instruction for the comment.
emit::Translator trapping(emit::Translator inner, driver::WordDecoder decode, std::shared_ptr<Counts> counts);

// One function as a file of its own.
struct One {
    std::string text;               // `#include "ppc_recomp_shared.h"`, an extern declaration for each function it calls, the function
    std::set<std::uint32_t> called; // the functions it calls, tail calls included (a branch out of it)
    std::size_t labels = 0;         // the branch targets inside it
    std::size_t words = 0;          // the words it holds
    std::vector<std::string> log;   // what the writer had to say
};

// The function at `address`: `code` is its bytes from `address` (big-endian), of which `size` are read, rounded down to a whole
// number of words (a body shorter than its size gives what it has). The functions it branches to are named `sub_<address>`; no
// other function is known, and no switch table (a bctr is an indirect call). The registers are kept as `config::kRegisterSettings` says,
// as in every program (the settings are the program's ppc_config.h).
One write_one(std::uint32_t address, ByteView code, std::uint32_t size, const emit::Translator& translate, const driver::WordDecoder& decode);

// ppc_config.h, ppc_context.h and ppc_recomp_shared.h of a program with no functions: what a file from `write_one` includes. The
// context header is the runtime's `ppc_context.h`.
std::vector<emit::File> runtime_files(std::string_view context_header);

// ---- compiling the output ---------------------------------------------------------------------------------------------------

// The compiler of the output: the runtime's own (the recompiled code uses clang's builtins, so it builds with clang-cl, as the projects do).
struct Compiler {
    std::filesystem::path program;                      // clang-cl.exe
    std::map<std::string, std::string> environment;     // what vcvars sets: the standard library's headers and the SDK
    std::filesystem::path simde;                        // the SIMDe headers ppc_context.h includes (xenonrecomp/thirdparty/simde)
};

struct CompileCheck {
    std::optional<bool> compiles;               // nothing when there is no compiler
    std::string message;                        // the compiler's complaint (3000 bytes at most), or why there was none
};

// Whether each of `files` (names in `folder`, which holds the headers they include) compiles, `jobs` at a time. The first failure's
// message is given, led by its file's name when there are several.
CompileCheck check_compiles(const std::filesystem::path& folder, std::span<const std::string> files, const Compiler& compiler, unsigned jobs = 1);

}  // namespace cb::recompile::standalone
