// build/compare/random_kinds.hpp -- random C programs of a kind each (inline functions, chained assignments, huge pointers ...), for 16 and 32 bits, that
// need no other compiler to judge them: what a program gives is worked out while it is made. An expression that would overflow, divide by 0 or lose a part
// of a float on the way is written in another form, until the whole program is C with one result.
#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "build/compare/compiler_run.hpp"

namespace cb::build::compare {

enum class Kind : std::uint8_t { Inline, Chains, Huge, Records, Conventions, BitFields, Wide, Floats, Switches, Alloca, Unreachable, Endings, Jumps, Longs, All };
inline constexpr std::array<std::string_view, 15> kKindNames = {"inline", "chains", "huge", "records", "conventions", "bitfields", "wide", "floats", "switches", "alloca", "unreachable", "endings", "jumps", "longs", "all"};
std::optional<Kind> kind_named(std::string_view name);

struct KindProgram {
    std::string source;                    // it has `unsigned results[N]` and `void start(void)`, _far with 16 bits
    std::vector<std::string> calls;        // what each of the results comes from
    std::vector<std::uint32_t> expected;   // what is there afterwards: words with 16 bits
};
// `word`: the bytes of an int, 2 or 4. `own_stack`: for a stack that is not in the data segment (/AMw). `long_long`: 16 bits, for our own front end:
// numbers of 8 bytes too, which Microsoft C 8 does not have. (With 32 bits the kind `wide` always has them.)
KindProgram random_kind(std::uint32_t seed, Kind kind, int word, bool own_stack = false, bool long_long = false);

// The program compiled by one of them and run: a line for each result that is not the one expected, or why it has none; "": all is right.
// `microsoft`: the folder of its compiler, 1.52c for 16 bits. `whole`: 32 bits by the generator that takes every function.
std::string wrong_in(const KindProgram& program, int word, std::string_view switches, MadeBy maker, const std::filesystem::path& folder, const std::filesystem::path& microsoft = {}, bool whole = false);

}  // namespace cb::build::compare
