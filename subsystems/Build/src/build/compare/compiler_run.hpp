// build/compare/compiler_run.hpp -- what the code of CodeBreaker's 16-bit C compiler does: random C functions compiled twice, by its own code generator
// (-zmsc: build/codegen16) and by Open Watcom's, and run in the emulator with the same arguments. Both must give the same results.
#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace cb::build::compare {

// A program made from a seed: globals, functions, and `start`, which calls each function several times and keeps what it gives in `results`.
// Nothing in it depends on what C leaves open (the order in which a sum's parts are worked out, a shift by too much, a division by 0).
struct RandomProgram {
    std::string source;
    std::vector<std::string> calls;   // what each of the results comes from
};
RandomProgram random_program(std::uint32_t seed);

struct RunResult {
    std::vector<std::uint16_t> results;
    std::string failed;   // why there are none
};
// The program compiled in `folder` (`own`: by the generator of its own), linked, and run from `start` to its end.
RunResult run_program(const RandomProgram& program, std::string_view switches, bool own, const std::filesystem::path& folder);

// `differs`: empty when both do the same, else a line for each result that is not. `not_judged`: why there is nothing to compare with (Open Watcom's
// own program fails: it divides an unsigned number as a signed one now and then).
struct Verdict {
    std::string differs, not_judged;
};
// `keep`: a folder the files of both are left in (own, watcom); empty: nowhere.
Verdict difference(const RandomProgram& program, std::string_view switches, const std::filesystem::path& keep = {});

}  // namespace cb::build::compare
