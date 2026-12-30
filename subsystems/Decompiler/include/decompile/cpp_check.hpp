// decompile/cpp_check.hpp -- does a C++ program the decompiler wrote compile? The C++ compiler of the machine reads it (syntax and meaning, no code
// made) and says where it does not: the line of each error. decompile/decompiler_lanes uses that to leave a function it could not write as C++ as a stub
// (translate/backends/cpp17_tree/native Options::stubs) instead of handing on a program that does not compile.
//
//     const Verdict v = check(text, x86, work);   // work: a folder for the compiler's files
//     v.ran             a compiler was found and run (false: nothing is known; the program is handed on as it is)
//     v.error_lines     the lines an error names, 1-based, in order (a repeated line once)
//     v.unread          part of the text was not read (no memory, a file another program held, the compiler did not start): no errors there says nothing
//     v.complete        the compiler gave all its errors (Visual C++ stops at a hundred: the rest show once those are dealt with)
#pragma once

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

#include "base/cache.hpp"

namespace cb::decompile::cpp_check {

struct Verdict {
    bool ran = false;
    bool complete = true;
    bool unread = false;
    std::vector<std::size_t> error_lines;
    std::vector<std::pair<std::size_t, std::string>> messages;   // each error: its line of the whole text, and what the compiler said
    std::string compiler;   // what read it ("Visual C++", "clang++"), for the trace
    std::string log;        // its messages
};

// `x86`: the program is 32-bit (Visual C++ is run for that target). `c_language`: the text is C (the companion unit), read as C. `kept`: where it is
// remembered what Visual Studio said of its compiler (kVisualStudio); without it, in `work`.
inline constexpr std::string_view kVisualStudio = "visual_studio";
Verdict check(std::string_view text, bool x86, const std::filesystem::path& work, bool c_language = false, base::cache::Cache* kept = nullptr);

// What reads the program, as text to key a kept verdict on: the compiler's kind, where it is and its version (for Visual C++ the newest
// toolset of that Visual Studio, so 2022 and 18 differ, and a toolset update does too). "none" when no compiler is found. The same
// program is judged differently by different compilers: a verdict kept for one is not the verdict of another.
std::string compiler_identity(bool x86);

// The same for a big program, read in parts: the text's first `header_lines` lines (what every function needs: the classes, the prototypes) and then,
// each in a translation unit of its own, the lines `first..last` (1-based, inclusive) of one part. A compiler stops after a hundred errors in a unit, and
// the parts are read side by side. `error_lines` are lines of the whole text; an error in the header is the header's own line.
struct Part {
    std::size_t first = 0, last = 0;
};
Verdict check_parts(std::string_view text, std::size_t header_lines, const std::vector<Part>& parts, bool x86, const std::filesystem::path& work, bool c_language = false,
                    base::cache::Cache* kept = nullptr);

// Whether what Visual C++ printed says that it could not read a unit: a fatal error or an error of the command line that names no line of the text.
bool says_unread(std::string_view log);

}  // namespace cb::decompile::cpp_check
