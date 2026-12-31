// build/compare/compiler_run.hpp -- what the code of CodeBreaker's 16-bit C compiler does: random C functions compiled twice, by it and by
// Microsoft's (or by it without optimization), and run in the emulator with the same arguments. Both must give the same results.
#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "build/compare/recorded_results.hpp"

namespace cb::build::compare {

// A program made from a seed: globals, functions, and `start`, which calls each function several times and keeps what it gives in `results`.
// Nothing in it depends on what C leaves open (the order in which a sum's parts are worked out, a shift by too much, a division by 0).
struct RandomProgram {
    std::string source;
    std::vector<std::string> calls;   // what each of the results comes from
    bool is_cpp = false;              // C++
    bool in_small_steps = false;      // ours works each value out by itself (codegen16/small_steps.hpp)
};
// `own_stack`: a program for a stack that is not in the data segment (/AMw): no near pointer leads to a local, and it has records, far pointers and
// pointers to functions in the frame.
RandomProgram random_program(std::uint32_t seed, bool own_stack = false);

struct RunResult {
    std::vector<std::uint16_t> results;
    std::string failed;   // why there are none
};
inline constexpr std::size_t kMostInstructions = 60'000'000;   // a program that takes more is stopped
enum class MadeBy : std::uint8_t {
    Own,
    Microsoft,
    Pc,   // the C compiler of this PC, for 32 bits (its cl.exe in the place of Microsoft's folder)
};
// The program compiled in `folder` by one of them (`microsoft`: Visual C++ 1.52c's folder), linked, and run from `start` to its end.
// (Microsoft's C++ calls its library for arrays of objects: LIB of that folder is needed then.)
RunResult run_program(const RandomProgram& program, std::string_view switches, MadeBy maker, const std::filesystem::path& folder, const std::filesystem::path& microsoft = {},
                      std::size_t most = kMostInstructions);

// `differs`: empty when both do the same, else a line for each result that is not. `not_judged`: why there is nothing to compare with.
struct Verdict {
    std::string differs, not_judged;
};
// `keep`: a folder the files of both are left in (own, microsoft, unoptimized); empty: nowhere.
// `microsoft`: Visual C++ 1.52c's folder. Where its program does another thing than ours, its program without optimization (/Od) is asked too: if that one
// agrees with ours, there is nothing to compare with.
Verdict difference(const RandomProgram& program, std::string_view switches, const std::filesystem::path& microsoft, const std::filesystem::path& keep = {});

// The same beside the results that are recorded: `differs` as above, `not_judged` when this program has no record.
// With CB_RECORD_RESULTS="<Visual C++ 1.52c's folder>;<2.0's>" a program that has none gets one first, if Microsoft's compiler and ours agree on it, both
// without optimization (/Od). Of C that Microsoft's does not take, what ours does without optimization is recorded, and marked so.
Verdict difference_recorded(const RandomProgram& program, std::string_view switches, RecordedResults& right);
// The same without another compiler, for programs that have no record: ours beside ours without optimization (/Od).
Verdict difference_alone(const RandomProgram& program, std::string_view switches, const std::filesystem::path& keep = {});
// The folder of Visual C++ 1.52c (0) or 2.0 (1) in CB_RECORD_RESULTS; nothing where it is not set.
std::optional<std::filesystem::path> recording_with(std::size_t which);
// Whether Microsoft's compiler does not take this C, by what it said: false at a fault of its own (C1001). Throws Error when it said nothing: it did not run.
bool is_refused_c(std::string_view said);

// The programs of a folder, each NAME.c or NAME.cpp with the switches its first line names (compiler_compare.hpp), `unsigned results[N]` and `void _far start(void)`:
// what each puts there beside NAME.results, where what Microsoft's compiler makes of it did (`microsoft`: its folder; that record is made anew first).
// Each is run as its switches say, and without optimization (/Od), which gives the same.
// A line for each program that does another thing, or that our compiler does not take.
struct ProgramsRun {
    std::size_t programs = 0;
    std::vector<std::string> wrong;
};
ProgramsRun run_folder(const std::filesystem::path& folder, const std::filesystem::path& microsoft, std::size_t jobs);

}  // namespace cb::build::compare
