// build/compare/compiler_run_32.hpp -- what the code of CodeBreaker's 32-bit C compiler does: random C functions compiled by its own code generator
// (-zmsc: build/codegen32) and by another compiler, and each called in the emulator with the same arguments. After every call both must have given the
// same result, left the same memory behind and kept the registers that are the caller's.
#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

#include "build/compare/compiler_run.hpp"

namespace cb::build::compare {

// How much of C the functions have: each level has what the ones below it have.
enum class Level : std::uint8_t { Numbers, Narrow, Pointers, Calls, Branches, Loops, Switches, Meetings, Volatile, Records };
inline constexpr Level kLastLevel = Level::Records;

struct RandomFunctions {
    enum class Convention : std::uint8_t { C, Standard, Fast };
    struct Function {
        std::string name;
        Convention convention = Convention::C;
        int result = 4;                                   // the bytes of what it gives in EAX, and in EDX when they are 8; 0: nothing
        int parameters = 0;                               // in words of 4 bytes: a record may have more than one
        bool gives_record = false;                        // to the address it is given before its parameters
        std::vector<int> in_registers;                    // Fast: the parameters' words in ECX and EDX
    };
    struct Call {
        int function = 0;
        std::vector<std::uint32_t> arguments;             // numbers, and addresses in the memory both have
    };
    std::string source;
    std::vector<Function> functions;
    std::vector<Call> calls;
    bool all_to_one_generator = false;                    // our code of every function by the generator that takes them all (codegen32/whole.hpp)
};
RandomFunctions random_functions(std::uint32_t seed, Level level);

// The functions compiled by both and called one after the other. `judge`: the other one (`microsoft`: the folder of Visual C++ 2.0).
// `keep`: a folder the files of both are left in (own, watcom, microsoft); empty: nowhere.
// `ours`: Own, or OwnFront.
Verdict difference_32(const RandomFunctions& program, std::string_view switches, MadeBy judge, const std::filesystem::path& keep = {}, const std::filesystem::path& microsoft = {},
                      MadeBy ours = MadeBy::Own);

// The same beside the results that are recorded (difference_recorded in compiler_run.hpp): of each call what it gives, and one number for the memory it leaves.
Verdict difference_recorded_32(const RandomFunctions& program, std::string_view switches, RecordedResults& right, MadeBy ours = MadeBy::OwnFront);

// The same without a record: ours beside ours without optimization (/Od), and beside what `pc` makes, the cl.exe of this PC's own compiler for 32 bits, when it is given.
Verdict difference_alone_32(const RandomFunctions& program, std::string_view switches, const std::filesystem::path& pc = {}, const std::filesystem::path& keep = {}, MadeBy ours = MadeBy::OwnFront);

// What a port of the emulated machine holds before anything is written to it: this and its own number.
inline constexpr std::uint32_t kPortsHold = 0x9A8B7C6D;

// A program with `unsigned results[calls]` and `void start(void)` compiled by one of them, run, and its results.
struct RunResult32 {
    std::vector<std::uint32_t> results;
    std::string failed;   // why there are none
};
RunResult32 run_program_32(const std::string& source, std::size_t results, std::string_view switches, MadeBy maker, const std::filesystem::path& folder, const std::filesystem::path& microsoft = {}, bool all_to_one_generator = false);

}  // namespace cb::build::compare
