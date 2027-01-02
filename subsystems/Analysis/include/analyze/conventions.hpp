// analyze/conventions.hpp -- how each function is called and what kind of function it is.
//
//     const call_graph::Graph graph = call_graph::build(image);
//     conventions::Facts facts = conventions::functions(image, graph);          // {start: fact}
//     facts.at(va).convention                "stdcall" | "cdecl" | "thiscall" | "fastcall" | "register"
//                                            16-bit: "pascal far" | "pascal near" | "cdecl far" | "cdecl near"
//     facts.at(va).args                      number of stack arguments (words in 16-bit code), when known
//     facts.at(va).arg_source                what says so: "return" (`ret N`), "callers" (the bytes callers remove after
//                                            calling it), "frame" (the argument slots it reads), "shape"
//     facts.at(va).reg_args                  registers it reads before writing them (ecx: `this`)
//     facts.at(va).result                    none | value | flag | float | wide (not known: nullopt)
//     facts.at(va).shape                     import thunk | jump thunk | empty | constant | leaf | calls | not code
//     ... frame, locals, saved registers, loops, inline string operations, floating point use, whether it takes a variable
//     argument list, a 16-bit function's entry sequence and, when it is a window, dialog, hook or enumeration procedure,
//     which.
//
// What each fact rests on is the code itself and its callers:
//
//   * a function that removes its own arguments says how many in its return instruction;
//   * one that leaves them to the caller is given away by its callers (`add esp, 8` after the call) and by the highest
//     argument slot it reads;
//   * a register read before anything wrote it was passed in;
//   * a result is a value the callers use, or that the function sets just before returning; callers that all ignore it,
//     and no path that sets it, mean there is none.
//
// The decompiler's description already carries the bytes a function removes on return. What it cannot yet be told, and this
// finds: the argument count of a caller-cleans function, register arguments, and a function that returns nothing.
// dispatch and structures read a smaller record of these facts (analyze/convention_facts.hpp): `summary()` makes it.
#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "analyze/call_graph.hpp"
#include "analyze/convention_facts.hpp"
#include "analyze/facts.hpp"
#include "analyze/native.hpp"
#include "knowledge/value.hpp"

namespace cb::analyze::conventions {

enum class Shape { ImportThunk, JumpThunk, Empty, Constant, Leaf, Calls, NotCode };
std::string_view name_of(Shape shape);   // "import thunk" "jump thunk" "empty" "constant" "leaf" "calls" "not code"

enum class ResultKind { None, Value, Flag, Float, Wide };
std::string_view name_of(ResultKind kind);   // "none" "value" "flag" "float" "wide"

// One function's facts.
struct Fact {
    Va addr = 0;
    std::string name;                                // its name, or its address in hex
    Shape shape = Shape::NotCode;
    std::optional<std::string> thunk_of;             // an import thunk's import ("USER32!X"), a jump thunk's target
    std::optional<std::int64_t> constant;            // shape Constant: what it returns
    std::vector<std::string> tail_calls;             // the names it jumps to, sorted
    std::optional<std::string> convention;
    std::vector<std::string> reg_args;               // registers read before written, sorted
    std::vector<std::string> any_value;              // registers read before written where any value does (not among reg_args)
    std::optional<std::int64_t> removes;             // bytes its return removes (0: the caller does); nullopt: no return seen
    std::optional<std::int64_t> args;
    std::optional<std::string> arg_source;
    std::map<std::int64_t, std::int64_t> arg_slots;  // offset of an argument slot the code reads -> the widest read
    bool callers_differ = false;                     // its callers clean up different numbers of bytes after it (a `...` function)
    bool frame = false;                              // builds a frame (push ebp / mov ebp, esp)
    std::int64_t locals = 0;
    std::vector<std::string> saved;                  // callee-saved registers it pushes
    std::optional<ResultKind> result;
    std::int64_t float_bytes = 0;                    // result Float: 4 (a float) or 8 (a double), by the last load before its returns
    std::int64_t callers_use = 0, callers_ignore = 0;   // what the callers do with a result: the evidence for `result`
    std::int64_t loops = 0;                          // branches back to or before themselves
    std::vector<std::string> string_ops;             // copy fill scan compare load, sorted
    std::int64_t float_instructions = 0;
    std::vector<std::int64_t> float_args;            // argument slots a float instruction reads, ascending
    bool variadic = false;
    std::vector<std::string> entry;                  // 16-bit: notes on the entry sequence
    std::optional<std::string> procedure;            // "window procedure" | "dialog procedure" | "hook procedure" | "enumeration procedure"
};

using Facts = std::map<Va, Fact>;   // by function start; every function of the image has one

// Bytes `ins` adds to what is pushed (negative: removes), or nullopt when it is not plain.
std::optional<std::int64_t> stack_delta(const Instruction& ins);

// How every function is called, worked out from the code and the callers the graph knows.
Facts functions(Image& image, const call_graph::Graph& graph);

// The functions of a 32-bit module that give nothing back: on one of their ways out EAX holds what the caller had in it, or what such a function left, and no
// code of the module reads their result (`kept`: functions whose result is somebody's, read or not seen). GDI32's BFF497EB gives a value on some ways and
// leaves EAX alone on another. Nor do those nothing of whose code shows a result: wherever they return, EAX has what a call left there or a value they used for
// something else themselves (COMCTL32's BFEF3C61, BFED90F7).
std::set<Va> give_nothing(Image& image, const Facts& facts, const std::set<Va>& kept);

// The functions of a 32-bit module that put EAX on the stack before they touch it and take it from there as the last thing they do, with no branch between: EAX is
// after a call of one what it was before, and their callers go on with it. (KERNEL32's BFF7426D, which leaves a critical section: `mov eax, result / push [section] /
// call BFF7426D / ret`. The callers gave back what was in a variable nothing set.)
std::set<Va> keep_eax(Image& image, const Facts& facts);

// The functions of a 32-bit module that give back 64 bits, in EDX and EAX: a caller reads what the call left in EDX, and the function puts something there on every
// way out. KERNEL32's BFF76994 adds two such numbers, QUARTZ's 7D1202C0 multiplies them. And those that have the name of a system function that does
// (gives_eight_bytes), and the stubs of such imports.
std::set<Va> wide_results(Image& image, const Facts& facts);

// What a function of the C library that works with fractions takes and gives, by its name, as a description's `P` line has it: floor "8f\t8f", pow "8f\t8f,8f",
// strtod "8f\t4,4"; nullopt for any other. (Its result is on the coprocessor's stack, where nothing in the program's own code says it is.)
std::optional<std::string_view> float_library(std::string_view name);

// Which of the C library's mathematics the function at `place` is, in a program of the 1990s that has the library in itself and no names: its first instruction
// takes a table that begins with the name (`mov edx, table / jmp`, table "\x04fmod ... 2"). "fmod" for the one a program calls; "_CIfmod" for the one the compiler
// calls, its numbers and its result on the coprocessor's stack. nullopt for any other. `read` gives the program's bytes. (Windows NT 4's Calculator.)
std::optional<std::string> mathematics_of(const std::function<Bytes(Va, std::int64_t)>& read, Va place);

// Whether a function of 32-bit Windows gives back 64 bits in EDX and EAX, by its name: a LARGE_INTEGER, a PHYSICAL_ADDRESS, a long long, a div_t. (Windows NT 4's
// File Manager divides by 1,024 with RtlExtendedLargeIntegerDivide until nothing is left: of 32 bits alone, the upper half never changed, and it never ended.)
bool gives_eight_bytes(std::string_view name);

// Whether a 32-bit function's own code shows that it gives nothing back (false: nothing says so). Visual C++ without optimisation loads EAX just before it
// jumps to the end, `return x;`, and a function that returns nothing comes there without; one with an exception frame puts the chain of handlers back with EAX.
bool gives_nothing_back(const Function& fn);
// Whether a 32-bit function built without optimisation shows that it gives something back: EAX is loaded from memory, or with a constant, and the code jumps to its end.
bool gives_something_back(const Function& fn);
// What a 32-bit function built without optimisation gives back at each jump to its end, in the order of the code: whether the value was put in a variable of its
// own just before (`r = f(); return r;`), one nothing else reads or writes. Empty: optimised code, or no such variable.
struct Returned {
    bool kept = false;
    int bytes = 0;                       // the variable's size
    std::optional<std::int64_t> first;   // the constant it was given before that
};
std::vector<Returned> returned_variables(const Function& fn);
// Where the code of an inline function ended, in a 32-bit function built without optimisation: Visual C++ leaves a jump to the next instruction there, whatever
// the function did (`{}` is that jump alone, `{ return x; }` has it before x is worked out). `from`: the jumps elsewhere in the function that come there.
struct InlinedEnd {
    Va at = 0;
    std::vector<Va> from;
    bool last = false;   // nothing but the function's own way out comes after it
};
std::vector<InlinedEnd> inlined_ends(const Function& fn);
// A `goto` of a 32-bit function built without optimisation, to a label near its end. Visual C++ 4 does not jump to the label itself but to a jump of its own, which it puts
// after the code of the function, before the way out (one for each `goto`); and after the first jump it leaves one to the label, which nothing reaches.
struct Goto {
    Va at = 0;             // the jump
    Va label = 0;          // where the label's code begins
    Va next = 0;           // where the jump after it goes, which nothing reaches: the label too
    bool chosen = false;   // `if (c) goto done;`: a conditional jump round it comes just before
    Va otherwise = 0;      // ... where the `else` of that ends (0: it has none)
    bool leaves = false;   // it is `if (c) return;`: to the way out itself, and with no second jump
};
// All of them, in the order of the code; empty where there are none, or where those to a label do not all go to one.
std::vector<Goto> gotos(const Image& image, const Function& fn);
// The comparisons with 0 that only numbers without a sign make (`cmp x, 0` and `jbe` or `ja`), where `x != 0` and `x == 0` say the same: the addresses of both instructions.
std::set<Va> above_zero(const Function& fn);
// The bytes of arguments a 32-bit function removes at each of its returns (`ret 8`); 0: none, or not the same at each.
std::int64_t removed_on_return(const Function& fn);
// What a 32-bit function built without optimisation calls (a function's address, or an import's slot) and puts in a variable each time: `v = g(); f(v);`, not `f(g())`.
std::set<Va> kept_after_calls(const Function& fn);
// Where a 32-bit function built without optimisation puts values in its frame: `mov [ebp - 8], eax` is place -8. What is worked out from `since` on goes there.
struct FrameStore {
    Va since = 0;
    Va at = 0;
    std::int64_t place = 0;
    bool object = false;   // the object of a method, put away as the function begins
};
std::vector<FrameStore> frame_stores(const Function& fn);
// What a 32-bit function built without optimisation calls with a structure of eight bytes by value (a POINT): both halves are loaded before the first is pushed, which
// it does for no two numbers. `before`: how many values stand before it among the arguments.
struct PairHandedOn {
    Va called = 0;   // a function, or an import's slot
    std::size_t before = 0;
    Va copied = 0;   // where the code puts it in a variable of its own first, which nothing else uses (0: it does not)
};
std::vector<PairHandedOn> pairs_handed_on(const Function& fn);
// The calls whose value a 32-bit function built without optimisation holds in EBX, from the call to the instruction that puts it there: it does so only for the first of
// two calls in one expression, `f() != g()`. (Which of the two is first is the compiler's choice, whatever side each is on.)
std::vector<std::pair<Va, Va>> held_results(const Function& fn);
// `return c ? a : b;` (or `return x && y;`) at the end of a 32-bit function built without optimisation, which both put in EAX before one jump to the way out; each of
// `if (c) return a; return b;` has its own. `first`: the constant that comes first in the code.
struct ReturnedChoice {
    std::optional<std::int64_t> first;
};
std::optional<ReturnedChoice> returned_choice(const Function& fn);
// Which of the sixteen groups Visual C++ 4 puts a local variable in by its name. In code built without optimisation the groups follow one another down the frame;
// in one group what was declared last is nearest to EBP. (`this` counts as declared first.)
int frame_group(std::string_view name);
// How many values a 32-bit function pushes between a call and the next one, by what is called (a function's address, or an import's slot), where nothing jumps
// in between and it is the same after each call of it: none says `f(a, g())`, where a was pushed before g was called; one says `v = g(); f(a, v)`.
std::map<Va, std::size_t> pushes_after_calls(const Function& fn);

// The smaller record dispatch and structures read.
ConventionFacts summary(const Facts& facts);

// A fact as the document the fact table keeps: the keys the analysis has always written (the optional ones only when they
// apply), `addr` and `kind` ("convention") included.
knowledge::Value to_value(const Fact& fact);

// A digest of a function's code that two copies of the same function share: its instructions as text, a branch inside the
// function by its distance from the start, any other target by its name.
std::string signature(Image& image, const Function& function);

// Groups of functions with the same code (the same source compiled more than once), by their first address. `least` is
// the fewest instructions a function may have to count.
std::vector<std::vector<Va>> duplicates(Image& image, std::size_t least = 6);

// The 16/32-bit bridge functions a module imports (empty when it is not such a layer), upper case, sorted.
std::vector<std::string> thunk_layer(const Image& image);

// ---- the report ------------------------------------------------------------------------------------------------------------

struct Counts {
    std::int64_t functions = 0;
    std::int64_t convention_known = 0;
    std::int64_t callee_removes_arguments = 0;
    std::int64_t caller_removes_arguments = 0;
    std::int64_t argument_count_known = 0;
    std::int64_t argument_count_from_return = 0;
    std::int64_t argument_count_from_callers = 0;
    std::int64_t argument_count_from_frame = 0;
    std::int64_t register_arguments = 0;
    std::int64_t this_in_ecx = 0;
    std::int64_t result_known = 0;
    std::int64_t result_none = 0;
    std::int64_t import_thunks = 0;
    std::int64_t jump_thunks = 0;
    std::int64_t tail_calling = 0;
    std::int64_t empty_or_constant = 0;
    std::int64_t leaf = 0;
    std::int64_t with_loops = 0;
    std::int64_t inline_string_operations = 0;
    std::int64_t floating_point = 0;
    std::int64_t variadic = 0;
    std::int64_t system_called_procedures = 0;
    std::int64_t duplicate_groups = 0;
    std::int64_t duplicate_functions = 0;
    std::int64_t bridge_imports = 0;
};

// A group of identical functions, as a fact: the first one's address and every one's name.
struct DuplicatesFact {
    Va addr = 0;
    std::vector<std::string> functions;
};

struct Report {
    Counts counts;
    Facts facts;
    std::vector<DuplicatesFact> duplicates;
    std::vector<std::string> bridge_imports;   // thunk_layer()
    std::vector<std::string> text;
};

Report analyse(Image& image, const call_graph::Graph& graph);

// The rows the fact table keeps of a report: one `convention` row per function, a `duplicates` row per group (addressed by its
// first function), and a `thunk_layer` row (no address) when the module is a bridge layer.
std::vector<facts::Row> fact_rows(const Report& report, ImageKind kind);

}  // namespace cb::analyze::conventions
