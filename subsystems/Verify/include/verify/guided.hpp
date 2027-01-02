// verify/guided.hpp -- inputs aimed at the branches no input has taken yet.
//
// A function verified on inputs that ran under half of its instructions is "verified (weak)": the rest was never
// compared. The fixed inputs (verify/lanes/win32 _vectors, _confirm_vectors) and the directed ones (constants and
// globals read off the code) stop at the first test they do not happen to satisfy. This generator watches each
// conditional jump of the ORIGINAL function -- which way it went, and what the comparison before it compared --
// and makes inputs for the side not taken yet:
//
//   * input-to-state: when a value the comparison saw is also in the input (an argument, the value imported calls
//     return, a word of the memory handed in), that place gets the value it was compared with, one either side
//     of it, or for a zero test the opposite of zero;
//   * otherwise the compared-with value is tried in each argument, and a few fixed changes (interesting integers,
//     what imported calls return) are tried on the inputs kept so far.
//
// An input is kept when the original then takes a branch direction, or runs an instruction, that no input before
// it did. Kept inputs are run on both sides by the comparer like any other.
//
//     guided_inputs(run, seeds, options) -> the new inputs
//
// `run(input)` traces the original and returns an Observation, or nothing when it cannot be observed. Nothing
// here knows the processor: the lanes (win32, win16, powerpc) supply `run`, and say in `Machine` how wide a word
// and which byte order theirs is.
//
// Words are `std::uint64_t` holding a value of the machine's word width (2, 4 or 8 bytes); arithmetic on them wraps
// at the width of the comparison being aimed at, as the emulated instruction would.
//
// Randomness: the "fixed changes" stage draws from a small generator (SplitMix64) seeded from `Options::seed`, so
// a run is reproducible; the draws are NOT those of any other language's generator.
#pragma once

#include <array>
#include <compare>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_set>
#include <utility>
#include <variant>
#include <vector>

#include "core/bytes.hpp"

namespace cb::verify::guided {

enum class ByteOrder : std::uint8_t { Little, Big };

// The processor's argument layout: byte order and the bytes in one argument word (2 for a 16-bit stack, 4, 8).
struct Machine {
    ByteOrder order = ByteOrder::Little;
    unsigned word = 4;
};

// A block of memory the input sets before the run.
struct MemInit {
    std::uint64_t address = 0;
    Bytes data;
    auto operator<=>(const MemInit&) const = default;
};

// What a lane adds to an input that guided search carries untouched: an integer or a list of integers (a lane's
// "ecx", "edx", "given", ...).
using Extra = std::variant<std::int64_t, std::vector<std::int64_t>>;

// One input to a function: its arguments, memory set beforehand, the value imported calls return.
struct Input {
    std::vector<std::uint64_t> args;
    std::optional<std::vector<MemInit>>
        mem_init; // absent: the lane's own memory; present (even empty): the input sets it
    std::optional<std::uint64_t> stub_ret;
    std::map<std::string, Extra> extra; // sorted by key: part of the input's identity
    std::map<std::string, std::uint64_t> answers; // what single calls return, by the name the lane gives each (Observation::answered)
    auto operator<=>(const Input&) const = default;
};

// The instruction that produced a comparison's flags. Only these change how a comparison is turned round; every
// other instruction (cmp, sub, ...) is `Other`.
enum class CompareOp : std::uint8_t { Test, And, Or, Dec, Inc, Add, Xor, Other };
CompareOp parse_compare_op(std::string_view mnemonic); // "test", "and", "or", "dec", "inc", "add", "xor"; else Other

// Where a value came from, when a lane followed it through the code: an argument, memory the input can set, or what a call was answered; and what was done
// to it since, so that the value to put there for a wanted result can be worked back.
struct Origin {
    enum class Kind : std::uint8_t { Arg, Memory, Answer };
    enum class Op : std::uint8_t { Add, Xor, And, Or, ShiftLeft, ShiftRight, Multiply, Negate, Not, ZeroExtend, SignExtend };
    struct Step {
        Op op = Op::Add;
        std::uint64_t by = 0;       // the other operand (an extension: the bytes extended from)
        unsigned size = 8;          // the operation's width in bytes: what is above it becomes zero
        std::uint64_t before = 0;   // the value it was done to
    };
    Kind kind = Kind::Arg;
    std::uint64_t index = 0;        // the argument's number, or the address
    std::string name;               // Answer: the call's (Observation::answered)
    unsigned size = 8;              // bytes of it that were read
    std::vector<Step> steps;
    std::uint64_t value = 0;        // what it is now
    void done(Op op, std::uint64_t by, unsigned width);
};
// What must be at the origin for the low `size` bytes of the value to be `wanted` (nullopt: nothing makes it that).
std::optional<std::uint64_t> worked_back(const Origin& origin, std::uint64_t wanted, unsigned size);

// What a comparison before a jump compared: the instruction, the operand size in bytes, the two values, and
// where each was read from (a stack slot or memory address), when known.
struct Compare {
    CompareOp op = CompareOp::Other;
    unsigned size = 4;
    std::uint64_t a = 0, b = 0;
    std::optional<std::uint64_t> a_at, b_at;
    std::optional<Origin> a_from, b_from;
};

// One conditional jump of a traced run.
struct Branch {
    std::uint64_t address = 0;
    bool taken = false;
    std::optional<Compare> compare; // what was compared just before it, when the lane could tell
};

// One trace of the original.
struct Observation {
    std::vector<Branch> branches;
    std::unordered_set<std::uint64_t> reach; // every address that ran (membership only)
    std::optional<std::uint64_t> stack_args_at;   // where those on the stack begin, if the places before it are not arguments (they came in registers)
    std::optional<std::uint64_t> args_at;    // where the first argument is on the stack
    std::uint64_t stack_low = 0, stack_high = 0;
    std::vector<std::pair<std::string, std::uint64_t>> answered; // what each call the run made was answered, in order
    std::optional<Origin> bad_pointer;       // the run ended at an address no memory can be at: where that came from
};

// An input already run, and what was seen: taken as a seed without running it again.
struct Seen {
    Input input;
    Observation observation;
};

using Run = std::function<std::optional<Observation>(const Input&)>;

struct Options {
    int budget = 96; // runs of the original spent on new inputs
    int keep = 16;   // inputs kept at most
    std::uint64_t seed = 0;
    Machine machine;
    std::span<const Seen> observed; // inputs already run, taken as seeds without running them again
    // Values to try as the answer of single calls when nothing aimed opens a branch; and rounds of that which may open nothing before it is given up.
    std::vector<std::uint64_t> answer_values = {};
    int patience = 0;
    std::vector<std::uint64_t> pointers = {}; // addresses of memory there is, to put where a run's bad pointer came from
    // Inputs to run before any made here, and kept as those are: where they take the function somewhere new.
    std::span<const Input> first = {};
    // Whether a value that was worked out on the way is looked for as what it came from: the number a chain of subtractions began with, two answers that make
    // one number, one byte of an answer. (What is tried first is another then, and so is what is found in the same number of runs.)
    bool origins = true;
};

// Inputs (beyond `seeds`) that take branch directions, or run instructions, the seeds did not.
std::vector<Input> guided_inputs(const Run& run, std::span<const Input> seeds, const Options& options = {});

// ---- the pieces, exposed for the lanes' tests and for tests of their own ------------------------------------

// The values a few fixed changes draw from.
extern const std::array<std::uint64_t, 12> kInteresting;

// A change to one operand that would send a comparison the other way: which operand (0 or 1), the value it had,
// the value to give it.
struct Flip {
    int operand = 0;
    std::uint64_t seen = 0, wanted = 0;
    friend bool operator==(const Flip&, const Flip&) = default;
};
std::vector<Flip> flips(const Compare& cmp);

// The compare of branch `at` as one of the value its chain of subtractions began with: `sub ax, 2BFh / jz / dec ax / jz` tests AX less 2C0h the second time,
// and AX itself is what an input holds. nullopt where nothing was compared; the compare as it is where nothing was taken off before it.
std::optional<Compare> first_compared(std::span<const Branch> branches, std::size_t at);

// Where in an input a value can be put.
enum class PlaceKind : std::uint8_t {
    Arg,     // `index` = the argument, `offset` = the byte within its word
    Addr,    // `index` = an address of memory the input does not set yet (added to mem_init)
    StubRet, // the value imported calls return
    Mem,     // `index` = the mem_init block, `offset` = the byte within it
    Answer,  // what the call `name` returns, `whole` as it is now; `offset` = the byte within it
};
struct Place {
    PlaceKind kind = PlaceKind::Arg;
    std::uint64_t index = 0;
    std::uint64_t offset = 0;
    std::string name = {};
    std::uint64_t whole = 0;
    std::string second = {}; // Answer: the call after it whose answer is the value's upper half (two words a call leaves in a local)
    friend bool operator==(const Place&, const Place&) = default;
};

// Places in input `v` to put a new value for operand `k` of comparison `cmp`: first where that operand was read
// from (an argument's stack slot -- also one past those given -- or any other memory the input can set), then
// every place in the input that holds the value it had, at most six; then the last calls answered with it.
std::vector<Place> places(const Input& v, const Observation& obs, const Compare& cmp, int operand, std::uint64_t value,
                          unsigned size, const Machine& machine, bool origins = true, std::size_t answers = 4);

// The input with `value` (of `size` bytes) put at `place`.
Input put(const Input& v, const Place& place, std::uint64_t value, unsigned size, const Machine& machine);

// The same with the value's origin known; nullopt where nothing at the origin gives `value`.
std::optional<Input> put(const Input& v, const Origin& origin, std::uint64_t value, unsigned size, const Machine& machine);

} // namespace cb::verify::guided
