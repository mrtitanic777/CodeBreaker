// build/compare/compiler_run.hpp -- what the code of CodeBreaker's 16-bit C compiler does: random C functions compiled twice, by its own code generator
// (-zmsc: build/codegen16) and by Open Watcom's, and run in the emulator with the same arguments. Both must give the same results.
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
    bool ours_alone = false;          // a function that our own generator does not take is an error, and not Open Watcom's to do
    bool in_small_steps = false;   // ... and this one works each value out by itself (codegen16/small_steps.hpp)
    bool is_cpp = false;           // C++: for our own front end and Microsoft's compiler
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
    Own,            // our code generator behind Open Watcom's front end
    OwnFront,       // ... behind our own (build/front)
    OpenWatcom,
    Microsoft,
    Pc,             // the C compiler of this PC, for 32 bits (its cl.exe in the place of Microsoft's folder)
};
// The program compiled in `folder` by one of them (`microsoft`: Visual C++ 1.52c's folder), linked, and run from `start` to its end.
// (Microsoft's C++ calls its library for arrays of objects: LIB of that folder is needed then.)
RunResult run_program(const RandomProgram& program, std::string_view switches, MadeBy maker, const std::filesystem::path& folder, const std::filesystem::path& microsoft = {},
                      std::size_t most = kMostInstructions);

// `differs`: empty when both do the same, else a line for each result that is not. `not_judged`: why there is nothing to compare with (Open Watcom's
// own program fails: it divides an unsigned number as a signed one now and then).
struct Verdict {
    std::string differs, not_judged;
};
// `keep`: a folder the files of both are left in (own, watcom, microsoft); empty: nowhere.
// `microsoft`: Visual C++ 1.52c's folder, when there is one: where the two are not the same, or one of them fails, what its program does is right.
// `ours`: Own, or OwnFront.
Verdict difference(const RandomProgram& program, std::string_view switches, const std::filesystem::path& keep = {}, const std::filesystem::path& microsoft = {}, MadeBy ours = MadeBy::Own);

// The same beside the results that are recorded: `differs` as above, `not_judged` when this program has no record.
// With CB_RECORD_RESULTS="<Visual C++ 1.52c's folder>;<2.0's>" a program that has none gets one first, if Open Watcom's compiler and Microsoft's agree on it.
Verdict difference_recorded(const RandomProgram& program, std::string_view switches, RecordedResults& right, MadeBy ours = MadeBy::OwnFront);
// The same without another compiler, for programs that have no record: ours beside ours without optimization (/Od).
Verdict difference_alone(const RandomProgram& program, std::string_view switches, const std::filesystem::path& keep = {}, MadeBy ours = MadeBy::OwnFront);
// The folder of Visual C++ 1.52c (0) or 2.0 (1) in CB_RECORD_RESULTS; nothing where it is not set.
std::optional<std::filesystem::path> recording_with(std::size_t which);
// Whether Microsoft's compiler does not take this C, by what it said: false at a fault of its own (C1001). Throws Error when it said nothing: it did not run.
bool is_refused_c(std::string_view said);

// The programs of a folder, each NAME.c or NAME.cpp (our own front end compiles that) with the switches its first line names (compiler_compare.hpp), `unsigned results[N]` and `void _far start(void)`:
// what each puts there beside NAME.results, where what Microsoft's compiler makes of it did (`microsoft`: its folder; that record is made anew first).
// Each is run as its switches say, in small steps, and without optimization (/Od), which gives the same.
// A line for each program that does another thing, or that our own generator does not take whole.
struct ProgramsRun {
    std::size_t programs = 0;
    std::vector<std::string> wrong;
};
// `maker`: Own, or OwnFront.
ProgramsRun run_folder(const std::filesystem::path& folder, const std::filesystem::path& microsoft, std::size_t jobs, MadeBy maker = MadeBy::Own);

}  // namespace cb::build::compare
