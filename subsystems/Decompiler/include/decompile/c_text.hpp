// decompile/c_text.hpp -- make the decompiler's output into C that a compiler accepts and that means what the original meant.
//
//     Compilable32 m = compilable32(services, module, functions, outdir);       a 32-bit module: its preamble, each function's C
//     Module16     m = compilable16(services, module, outdir);                  a 16-bit module: one L2 module made, its C per
//                                                                               function, and what 16-bit code needs said
//     ModulePPC    m = compilable_powerpc(services, module, outdir);            a PowerPC image: the same, with its imports
//
// The decompiler writes each function; what is left for a module to decide is what no single function can: the types of the
// globals the functions share, the structures recovered, which functions are called through a pointer, the selectors a 16-bit
// module's code uses as values, the data a function reads through CS from beside its code, the software interrupts it takes,
// and every declaration the C of the whole needs ahead of it. Those decisions are made here, from what each function was found
// to use (the C back end's report of it) and from the binary.
//
// What this module asks of the rest of CodeBreaker -- the decompiler proper (running the native program, writing a function's C
// from its L2 document), the symbol tables, structure recovery, the PowerPC reader -- it asks through `Services`; the C
// back end's module planners are asked through the L2 library Services hands out. A test gives it recorded answers.
//
// The facts a function is written with and what the back end reports of it are `ModuleFacts`; the plans the back end hands the
// module and the module hands back (a frame plan, the segments' values, the places in a code segment) are the library's own
// documents and cross as JSON text in `plans`.
#pragma once

// <windows.h> defines `near` and `far` as empty macros; this header uses them as names, whatever was included before it.
#ifdef near
#undef near
#endif
#ifdef far
#undef far
#endif

#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "core/arena.hpp"
#include "core/bytes.hpp"
#include "core/ordered_map.hpp"
#include "core/core16_types.hpp"
#include "decompile/calls16.hpp"
#include "decompile/describe.hpp"
#include "decompile/try_frames.hpp"
#include "decompile/globals16.hpp"
#include "decompile/struct_text.hpp"
#include "decompile/structs16.hpp"
#include "l2/ir.hpp"
#include "l2/l2.hpp"
#include "l2/native_l2.hpp"

namespace cb::decompile::c_text {

using core16::FunctionNotes;
using core16::SegOff;
using core16::StructNote;
using Va = std::int64_t;

// ---- constants --------------------------------------------------------------------------------------------------------

// The options the 32-bit compiler is given (decompiled C is stdcall by default: -ecd).
std::span<const std::string_view> cflags();
// The C the 16-bit modules' headers start with (base types, helpers); the 32-bit one is the types and helpers below.
std::string_view header16();
// `#define SEG_PTR(T, s) ...`
std::string_view seg_ptr();
// The registers of a software interrupt's record, in the record's order.
std::span<const std::string_view> interrupt_registers();
// The decompiler's names for instructions C has no word for, in a 16-bit module, and the C declaring each.
const OrderedMap<std::string, std::string>& intrinsics16();

// ---- what a module says of a function and what writing it reported -----------------------------------------------------

// An interrupt a module takes, a function's heading and what its tree names, as the C back end reports them (translate/backends/c/facts.hpp).
using Interrupt = translate::ctree::Interrupt;
using Interrupts = translate::ctree::Interrupts;
using Heading = translate::ctree::HeadingFacts;
using NamesUsed = translate::ctree::NamesUsed;
using CodeReads = translate::ctree::CodeReads;

// The imports a 16-bit module's code uses for their value (describe's selector imports: made-up value -> import, how).
using SelectorImports = std::map<Va, describe::SelectorImport>;

// The facts of a 32-bit module that are the same for every function of it (its function names, the globals it calls through, the
// globals that hold pointers, the arguments its definitions take). They are held once and shared by every function's ModuleFacts:
// a copy of each in each function's facts was most of what a 32-bit module's C cost.
struct FlatShared {
    std::set<std::string> functions;
    std::set<std::string> imports;      // the functions of other modules, declared without their parameters
    std::set<std::string> called_through;
    std::set<std::string> pointer_globals;
    std::map<std::string, std::int64_t> takes;
};

// The module's facts handed to the C back end for ONE function, and what the back end leaves in them. The 16-bit ones are
// module_facts16()'s plus the module's later decisions; the 32-bit and PowerPC ones are what compilable32 and
// compilable_powerpc decide.
struct ModuleFacts {
    enum class Path { Flat32, Win16, PowerPc };
    Path path = Path::Flat32;
    bool have_code = false;                              // 16-bit: the segment's bytes were known (widths, loads ... are then said)

    // --- given, 16-bit
    std::optional<std::string> distance;                 // "far" | "near"
    std::optional<std::string> model;                    // "__stdcall16far" ...
    bool far_return = false;                             // it returns a far pointer
    std::optional<Va> selector;                          // the made-up selector of its code segment
    std::map<std::string, std::int64_t> widths_far;      // {a<n>: bytes the original reads through far pointer argument n}, as a far function
    std::map<std::string, std::int64_t> widths_near;     //   ... as a near function
    std::set<std::int64_t> loads;                        // BP offsets of the argument words loaded as far pointers
    bool exported = false;                               // starts with Windows' export prologue
    bool loadds = false;                                 // loads its own data segment whoever calls it
    bool selector_structs = false;                       // structures of selectors are recovered
    bool callee_pops = false;
    std::set<std::string> register_callees;              // the module's functions that take arguments in registers
    bool stack_apart = false;                            // the stack is not in the data segment (a library's: it runs on its caller's)
    bool without_notes = false;                          // no notes above a function (the module's C)
    SelectorImports selector_values;                     // imports used for their value
    std::map<std::int64_t, std::string> code_places;     // {node: the code segment's member written there} (code_segment_data)
    std::shared_ptr<const globals16::Table> ds_globals;  // the module's data-segment globals by name (globals16.hpp)
    std::shared_ptr<const globals16::Arrays> ds_arrays;  // ... and its arrays (g_0010[i])
    std::shared_ptr<const structs16::Structs> structs;   // the structures behind its tables of handles (structs16.hpp)
    std::shared_ptr<const structs16::ParamTypes> param_types;   // the SDK's parameter types of the imports called by prototype (locals16)
    std::shared_ptr<const std::map<std::string, std::string>> result_types;   // {import symbol: the SDK's result type} (locals16::types)
    std::int64_t ds_size = 0;                            // the data segment's size
    std::shared_ptr<const std::map<std::string, std::string>> import_names;   // {import symbol (KERNEL_18): its real name}, for naming locals
    std::shared_ptr<const calls16::Signatures> pascal_calls;  // the imports the module calls in the SDK's argument order (calls16.hpp)
    std::shared_ptr<const calls16::Signatures> sdk_declared;  // every import the SDK declares a Pascal function (farptr16's evidence)
    std::shared_ptr<const std::set<std::string>> called_inside;   // the functions the module's own code calls (farptr16 keeps their words)
    std::shared_ptr<const calls16::ConstantName> constant_names;   // the SDK's names for the numbers they are called with
    // the SDK's name for a number the function (by its name) returns (describe::Knowledge::result_constant16)
    std::shared_ptr<const std::function<std::optional<std::string>(std::string_view function, std::int64_t value)>> result_names;

    // --- given, 32-bit and PowerPC
    std::set<std::string> functions;                     // the module's functions
    std::map<std::string, std::int64_t> struct_sizes;    // {structure name: bytes} recovered up to this function
    std::set<std::string> called_through;                // globals the module calls through
    std::map<std::string, std::string> aliases;          // {global: alias used at this function's own width}
    std::set<std::string> pointer_globals;               // globals holding pointers
    std::map<std::string, std::int64_t> takes;           // {function: arguments its definition takes}, not __cdecl ones
    std::optional<std::map<std::string, struct_text::PlannedParam>> struct_fields;   // the fields of the structures this function reads through its parameters
    std::shared_ptr<const FlatShared> shared;            // when set, the module's `functions`, `called_through`, `pointer_globals` and `takes` are these (and the four above are empty)

    // --- left by the back end
    std::optional<std::string> declared;                 // 32-bit and PowerPC: its heading as written
    std::optional<std::string> registers;                // "ecx" | "edx": where its first argument(s) travel
    std::set<std::string> structs_used;                  // structures its text names
    bool novalue = false;                                // PowerPC: it leaves nothing in r3 worth reading
    Interrupts interrupts;
    std::vector<std::string> selector_decls;
    std::map<std::string, std::map<std::string, std::map<std::int64_t, std::string>>> selector_shared;   // {structure: {function: {offset: type}}}
    std::map<std::string, std::string> selector_imports; // import -> "segment" | "offset"
    std::optional<NamesUsed> names;
    std::map<std::string, std::string> local_names;      // 16-bit: {placeholder local: the name it is given in the source form} (locals16)
    std::map<std::string, std::string> local_types;      // 16-bit: {variable: the SDK type it is declared with in the source form} (locals16)
    std::set<std::string> pascal_misfits;                // 16-bit: imports of pascal_calls a call of this function did not fit (calls16)
    std::set<std::string> constants_named;               // 16-bit: the SDK's constants its calls are written with (m.h defines them)
    std::set<std::int64_t> data_bytes_named;             // 16-bit: the data segment's bytes its far addresses are written as (g_01e0; m.h defines them)
    std::optional<Heading> heading;
    std::optional<CodeReads> code_reads;                 // 16-bit: what it found of its reads through CS
    // The documents the back end's planners answer and the module carries from one pass to the next, by key ("frame",
    // "frame_slots", "segment_values", "selector_renames"): the back end's documents, as the text it wrote them.
    OrderedMap<std::string, std::string> plans;
    // The back end wrote it: flags() reads the facts it was given (otherwise none).
    bool left = false;
};

// The facts a function is written with, typed as the C back end takes them (translate/backends/c/facts.hpp): they point into
// `facts` (and its module-wide part), which must outlive them. And what the back end reported of it, put into the facts
// (decompiler_facts.cpp).
translate::ctree::Given given_of(const ModuleFacts& facts);
void apply_left(ModuleFacts& facts, translate::ctree::Left&& left);

// ---- what c_text asks of the rest ---------------------------------------------------------------------------------------

using SegmentImages = std::map<std::int64_t, Bytes>;

// What the native decompiler made of the functions asked for: each one's C (empty text when the decompiler made none), the
// order, the address of each, what it said besides the C. The notes point into `arena`.
struct Decompiled {
    OrderedMap<std::string, std::string> texts;
    std::vector<std::string> order;
    std::map<Va, std::string> by_va;
    std::map<std::string, FunctionNotes> notes;
    std::map<std::string, describe::NumberedImport> numbered;   // imports by number, as the description named them
    std::map<std::string, std::int64_t> renamed;                // the bytes removed by imports whose C name is not their own (describe::PeDescription)
    std::vector<std::string> placed;                           // the imports by their made-up addresses, and the functions that only jump to one
    std::map<std::string, std::string> stubs;                  // (describe::PeDescription)
    std::shared_ptr<Arena> arena;
    std::map<Va, tries::Frame> tries;      // the functions whose `__try` the decompiler was shown (try_frames.hpp)
    std::map<Va, std::uint32_t> depths;    // 32-bit x86: how many bytes below its entry stack pointer a function's own frame reaches, where its first instructions say
    std::map<Va, std::string> described;   // x64: every function the description names, the runtime library's (not decompiled) too
    // On a computer with little memory: each function's L2 document deflated, by name, in place of the tree in its notes. A tree is made of it
    // when it is worked on (compilable32 asks for one function at a time).
    std::map<std::string, Bytes> packed;
};

// ... and of a 16-bit module: the description holds each function's notes.
struct Decompiled16 {
    OrderedMap<std::string, std::string> texts;
    std::vector<std::string> order;
    std::map<Va, std::string> by_va;
    std::shared_ptr<describe::NeDescription> description;
    std::shared_ptr<Arena> arena;
};

class Services {
public:
    virtual ~Services() = default;

    // ---- the decompiler proper (decompile/decompiler)
    // The native program's output for a 32-bit module's functions, with the L2 documents kept (not yet written as C). No functions
    // given: the module's own starts (a PowerPC image states them).
    virtual Decompiled raw(const std::filesystem::path& module, std::span<const Va> functions, const std::filesystem::path& outdir) = 0;
    // The same with each `__try` of 32-bit x86 code shown, where it can be: for compilable32, which writes them. `pack`: x86's trees packed
    // (Decompiled::packed).
    virtual Decompiled raw_with_tries(const std::filesystem::path& module, std::span<const Va> functions, const std::filesystem::path& outdir, bool /*pack*/) {
        return raw(module, functions, outdir);
    }
    // A 16-bit module decompiled (its functions found, rounds repeated until no new one shows).
    virtual Decompiled16 decompile16(const std::filesystem::path& module, const std::optional<std::filesystem::path>& outdir) = 0;
    // A function's C written by the C back end from its L2 document in place of the printed text (`text`); without a document
    // or with one the back end declines, the printed text stays. Sets notes.from_l2. `images`: the code, for the passes that
    // read it. `module`: what the module says of the function, and where the back end puts what it reports. `text` empty:
    // the answer is the C only when written, else nullopt.
    virtual std::optional<std::string> c_from_l2(const std::optional<std::string>& text, FunctionNotes& notes,
                                                 const std::optional<SegmentImages>& images, ModuleFacts* module) = 0;
    // Whether the native program recovers structures for this 16-bit description; whether the L2 trees are given the passes that
    // read the code; the segments' bytes as those passes read them.
    virtual bool recovers_structures(const describe::NeDescription& description) = 0;
    virtual bool tree_images() = 0;
    virtual SegmentImages segment_images(const describe::NeDescription& description) = 0;

    // ---- what the symbol tables and the readers say
    // The L2 core library (the C back end's planners).
    virtual const translate::native_l2::Library& library() = 0;
    // {C name: DLL} of what a PE module imports by name.
    virtual std::map<std::string, std::string> import_dlls(const std::filesystem::path& module) = 0;
    // The functions of a 32-bit module whose calls through a pointer are all of C functions: the caller removes the arguments (its own code says so).
    virtual std::set<Va> callers_of_c_pointers(const std::filesystem::path& module) { (void)module; return {}; }
    // Of the functions that call both kinds through pointers: the fields of structures their C functions are called from.
    virtual std::map<Va, std::set<std::int64_t>> fields_of_c_pointers(const std::filesystem::path& module) { (void)module; return {}; }
    // Those that hand their call on to code that takes off as many arguments as the call has (KERNEL32's way into the drivers).
    virtual std::set<Va> hand_on(const std::filesystem::path& module) { (void)module; return {}; }
    // Bytes of arguments `dll`'s export removes from the stack; nullopt when not known.
    virtual std::optional<std::uint32_t> argument_bytes(std::string_view dll, std::string_view name) = 0;
    // The structures recovered for a 32-bit module (nullopt: the analysis cannot).
    virtual std::optional<std::vector<struct_text::Structure>> recover_structures(const std::filesystem::path& module) = 0;
    // Where a PowerPC image's bytes sit and which stubs are its imports.
    virtual describe::PowerPcFacts powerpc_facts(const std::filesystem::path& module) = 0;
};

// The switches of the module (each was an environment variable; `from_environment` reads them).
struct Policy {
    bool selector_structs = true;   // structures of selectors recovered (CB_SELECTOR_STRUCTS=0 turns off)
    bool code_data = true;          // the data a function reads through CS beside its code, by name (CB_CODE_DATA=0)
    bool prototypes = true;         // functions declared with their parameters where every call agrees (CB_PROTOTYPES=0)
    static Policy from_environment();
};

// ---- 32-bit --------------------------------------------------------------------------------------------------------------

// A 32-bit module made compilable as a whole: the preamble every function's text is compiled after, each function's C, the
// order, the address of each, the imports used, which functions take their first argument in ECX or EDX, each one's L2 document
// and its declaration (`;` ended). The documents point into `arena`.
struct Compilable32 {
    std::string preamble;
    OrderedMap<std::string, std::string> texts;
    std::vector<std::string> order;
    std::map<Va, std::string> by_va;
    std::vector<std::string> imports;
    std::set<std::string> in_ecx, in_edx;
    std::map<std::string, translate::ir::Node*> docs;
    std::map<std::string, std::string> declarations;
    std::shared_ptr<Arena> arena;
};
Compilable32 compilable32(Services& services, const std::filesystem::path& module, std::span<const Va> functions,
                          const std::filesystem::path& outdir);
// A 32-bit function's C without the upper halves of what its caller had in EBX, ESI and EDI: `mov si, ax / push esi` pushes a short, and what is above it
// is nobody's. They are written as 0; the name they came from goes when nothing else reads it.
std::string without_leftover_halves(std::string text);
// ... with what it reads through FS (the thread's block, the processor's in the kernel) read by the header's helpers: `fs_dword(0x18)` for
// `*(int4 *)(unaff_FS_OFFSET + 0x18)`, which read a variable nobody gave. A store, and the chain of exception frames at FS:0, stay as they were.
std::string with_fs_reads(std::string text);
// How far below its entry stack pointer a 32-bit function's frame reaches, by its first instructions (`push ebp; mov ebp,esp; sub esp,28h`: 2Ch); 0 where they do not say.
std::uint32_t frame_depth(ByteView code);
// A function's C with the whole of the original's frame: the room below its lowest local, which has no name, as `_below`. (Windows NT 4's Scheduler writes a number's
// digits backwards, from a local down into that room; with none there they went over the registers its caller wants back, and the service stopped.)
std::string with_whole_frame(std::string text, std::uint32_t depth);
// ... and the variable left, where something is stored through it, given the block's own address: `unaff_FS_OFFSET = (int4 *)fs_base();`.
std::string with_fs_base(std::string text);
// A field declared as the address of a function, counted from as the number it is: `(int4)p->f_1c + 0x5c`. `structs`: the structures' declarations.
std::string with_code_fields_counted(std::string text, std::span<const std::string> structs);
std::string fs_base_helper();
// The last step of a 32-bit function's C: the decompiler's words C has not, said in C's (c_text_repair.cpp names each).
std::string with_c_words(std::string text);
std::string with_c_functions_as_code(std::string_view text, const std::set<std::string>& c_functions);
// Whether an import that takes nothing off the stack is a function of Windows without arguments, `GetLastError`, whose name in Microsoft's import library is
// `_GetLastError@0`, and not one its caller cleans up after: the C library's, or one with any number of arguments (`wsprintfW`, which a call in `texts` gives some).
bool takes_no_arguments(std::string_view dll, std::string_view name, std::span<const std::string* const> texts);
// ... without the variables no machine has room for and nothing reads: `int2 aiStackY_7ffffffe [1073741539];`, left where a function compares a pointer
// with a place beyond its own frame (SPOOLSS's STRING_HANDLE_bind). Visual C++ stops at one (C1126).
std::string without_impossible_locals(std::string text);
// A local declared as a function (`code cVar1;`, the first byte of a table with code behind it) is a byte, and one of eight bytes that only its first half was
// declared of (`_iStackY_24 = CONCAT44(a4,a3)`, CMD's CopyProgressRtn) is declared whole.
std::string with_declared_locals(std::string text);
// The same from what the decompiler already made of them.
Compilable32 compilable32(Services& services, const std::filesystem::path& module, Decompiled made);

// ---- 16-bit --------------------------------------------------------------------------------------------------------------

// What the data read through CS in a code segment came to: reads placed in a structure, named, why some were left.
struct CodeSegmentReport {
    std::int64_t read = 0;
    std::int64_t named = 0;
    std::vector<std::string> left;
    std::vector<std::int64_t> placed;
};

// A 16-bit module made compilable: one L2 Module (`made`, each function a MethodDecl with its C) and what the 16-bit build needs
// said of the module beside it.
struct Module16 {
    translate::l2::Made made;
    std::shared_ptr<describe::NeDescription> description;   // its notes hold each function's L2 document (they point into `arena`)
    std::shared_ptr<Arena> arena;
    std::set<std::string> near, wide, novalue;               // functions the original returns from near, with a 32-bit result, with no value
    Interrupts interrupts;                                   // (vector, registers) of the interrupts taken
    std::map<std::string, std::string> selector_imports;     // import -> "segment" | "offset": imports used for their selector or offset
    std::set<std::string> exported_prologue;                 // far functions the original starts with Windows' prologue
    std::map<std::string, std::string> failed;               // {function: why the build must replace it}
    std::set<std::string> prototyped;                        // functions declared with parameters
    std::map<std::string, std::string> declarations;         // each function's declaration, argument list left open
    std::map<std::int64_t, std::string> code_data;           // {segment: the C defining its codebreaker_code_<n> structure}
    std::map<std::int64_t, CodeSegmentReport> code_reads;
    std::map<std::string, std::pair<std::string, std::int64_t>> imports;   // {symbol: (module, ordinal)} of the imports called
    std::map<std::string, std::pair<std::string, std::string>> named_imports;   // the same of those imported by name: {symbol: (module, name)}
    std::map<std::int64_t, Bytes> segments;                  // {segment: its bytes}, for data.c
    bool bios_data = false;                                  // reads the BIOS data through selector 0040h
    std::map<Va, SegOff> where;                              // function address -> (segment, offset)
    std::map<std::string, std::map<std::string, std::string>> local_names;   // {function: {placeholder local: its name}} (locals16)
    std::map<std::string, std::map<std::string, std::string>> local_types;   // {function: {variable: its SDK type}} (locals16::types)
    std::set<std::string> value_imports;                     // imports declared as a byte: their selector or offset is used, and they are never called
    std::set<std::string> pascal_imports;                    // imports declared __pascal and called in the SDK's order (calls16): the symbol is NAME
    // {import declared __pascal: (the SDK's result type, its parameters' types)}: the source form declares them so (build/source_form)
    std::map<std::string, std::pair<std::string, std::vector<std::string>>> import_sdk;
    std::map<std::string, std::uint32_t> constants;         // the SDK's constants the calls are written with, and their values (m.h defines them)
};
Module16 compilable16(Services& services, const std::filesystem::path& module, const std::optional<std::filesystem::path>& outdir,
                      const Policy& policy = {});

// What the module says of a 16-bit function that its C is written with. `code` is the segment's bytes (none: not known); `seg`
// the number of the function's segment.
ModuleFacts module_facts16(std::optional<ByteView> code, std::int64_t off, std::int64_t end, const std::optional<std::string>& distance,
                           const std::optional<std::string>& model, const std::optional<Va>& dgroup, bool far_return,
                           const std::optional<std::int64_t>& seg = std::nullopt);

// The bytes of a string as a C string literal, when they are text.
std::optional<std::string> string_literal(ByteView chunk);

// The structures of global selectors: one per global for the whole module where every function's fields agree, else each
// function's own. `shared` is {structure: {function: {offset: type}}}. -> the declarations, and {function: {the module's name:
// its own}}.
struct SharedSelectorStructs {
    std::vector<std::string> declarations;
    std::map<std::string, std::map<std::string, std::string>> renames;
};
SharedSelectorStructs shared_selector_structs(const translate::native_l2::Library& library,
                                              const std::map<std::string, std::map<std::string, std::map<std::int64_t, std::string>>>& shared);

// "int<vector hex 2>_<registers joined by _>" (the helper's name).
std::string interrupt_helper_name(std::uint32_t vector, std::span<const std::string> registers);
// The header's part for the interrupts a module takes.
std::vector<std::string> interrupt_helpers(const Interrupts& used);
// A function's text with the record of its interrupts' registers as its first local, when it takes any.
std::string with_interrupt_local(std::string text);
// `f == (code)0xb8`, the first byte of a function's instructions compared, written as a read of that byte: `*(uint1 __far *)f == 0xb8`. For each word
// `is_function` accepts; those read so are added to `read`. (The C runtime of a DLL reads its data segment's selector out of an exported function
// Windows has patched: `mov ax, DGROUP`.)
std::string with_function_bytes(std::string text, const std::function<bool(std::string_view)>& is_function, std::set<std::string>& read);
// `stack0x0007`, the decompiler's name for the upper bytes of a parameter that it splits, as a local of its own, where the function sets it before it
// reads it. Read first, they are the caller's: the text stays, and does not compile.
std::string with_split_parameters(std::string text);
// A text of one of the module's data segments passed as its offset, a plain number, beside the segment (`f(0x28,((uint2)((uint4)(void __far *)codebreaker_segment_5 >> 16)))`
// or the far pointer made of both): the number by the text's name, text_5_0028. `segments`: each such segment's bytes; the names used are added to `named`, as
// segment and offset.
std::string with_named_texts(std::string text, const std::map<std::int64_t, ByteView>& segments, std::set<std::pair<std::int64_t, std::int64_t>>& named);
// The text that starts at `at` of a segment (right behind another's end, or at its start); nullopt: none does.
std::optional<std::string> text_of_segment(ByteView segment, std::int64_t at);
// The variables a function uses fewer bytes of than others do, each written as those bytes: `(*(uint2 *)&xRam101803dc)`. `narrower` answers with the
// type for a name (`uint2 *`), or with nothing where the name is used whole.
std::string with_narrower_globals(std::string text, const std::function<std::optional<std::string>(std::string_view prefix, std::uint32_t address)>& narrower);
// Assembly for the routines the interrupt helpers call. `vectors` are the interrupt vectors taken.
// (`segment`, `segment_class`: where they go)
std::string interrupt_routines(const std::set<std::uint32_t>& vectors, const std::string& segment = "_TEXT", const std::string& segment_class = "XCODE");

// ---- PowerPC -------------------------------------------------------------------------------------------------------------

struct ModulePPC {
    translate::l2::Made made;
    std::set<std::string> novalue;                              // functions that return nothing
    std::map<std::string, std::int64_t> externs;                // {name: address in the original} of the imports used
    std::map<std::string, std::set<std::int64_t>> calls;        // {callee: the numbers of arguments its calls pass}
    std::map<std::string, std::int64_t> argc;                   // {extern: argument count}
    describe::PowerPcFacts image;
};
ModulePPC compilable_powerpc(Services& services, const std::filesystem::path& module, const std::filesystem::path& outdir);

// ---- x64 -----------------------------------------------------------------------------------------------------------------

// An x64 module made compilable by Visual C++'s x64 compiler (c_text_x64.cpp). What the rebuilt functions reach that they do not
// have is the original's, where the original has it: a global by its address, an import through its slot, a function not rebuilt
// (the runtime library's) by its address -- so the rebuilt image is run beside the original.
struct ModuleX64 {
    translate::l2::Made made;                         // the header and each function's C, by address
    std::map<std::string, std::uint64_t> outside;     // {name the C calls: where in the original} of what it reaches that is not rebuilt
    std::set<std::string> novalue;                    // the functions the decompiler found to return nothing (written to return uint8)
    std::set<std::string> four_bytes, floats, doubles;   // ... and those whose C returns a number of four bytes, a `float4`, a `float8`
    std::set<std::string> system_v;                   // ... and those of the System V convention (declared CB_SYSV in the header; clang's to compile)
    std::uint64_t image_base = 0;
    // A C++ program's: the classes its run-time type information names, declared in the header (decompile/cpp_text_x64), and
    // {the function's C name: the member it is written as} for its methods, whose texts are C++ (by the member's name).
    std::size_t classes = 0;
    std::map<std::string, std::string> methods;
    bool cplusplus = false;                           // written in C++: every function's text is C++ (as_cpp_function, or a method's)
};
// What a C++ function's text begins with after its brace: its C name bound to the C++ function (the line ends `=" __FUNCDNAME__)`),
// so that C that calls it by that name, taking any arguments, links to it.
inline constexpr std::string_view kCppAlternateName = "#pragma comment(linker, \"/ALTERNATENAME:";
// A C++ program's function `name`, its decompiled C written as C++: `return;` in a function giving a value goes to its end
// (`goto cb_return;`), where it runs off as C's `return;` does (the result register as it is), a call
// through a pointer `(*)()` takes any arguments `(*)(...)`, and the body begins by binding the C name to the C++ function.
std::string as_cpp_function(std::string_view name, std::string text);
ModuleX64 compilable_x64(Services& services, const std::filesystem::path& module, const std::filesystem::path& outdir);
// A 64-bit C program as the source a person is given (c_text_x64_source.cpp): the header its functions need, and the functions as they are judged, a
// function that returns nothing `void` again where no caller takes a result from it. `left`: those with no C a compiler takes, as the decompiler wrote them.
struct SourceX64 {
    std::string header;
    OrderedMap<std::string, std::string> texts;
    std::vector<std::string> order;
    std::set<std::string> left;
};
SourceX64 source_x64(const ModuleX64& module, const OrderedMap<std::string, std::string>& decompiled, const std::vector<std::string>& order);
// One function's text as compilable_x64 writes it, of the rewrites a text needs on its own: the decompiler's names for parts of
// variables, unnamed fields, 128-bit products, whole-array assignments, labels at a block's end, locals it reaches as pointers.
// (`wide_fields`: the structures' fields of 9 to 16 bytes, `structure.f_10`, and how many)
std::string x64_function_text(std::string_view text, const std::map<std::string, std::int64_t>& struct_sizes = {}, const std::map<std::string, int>& wide_fields = {});
// `s` with the plain numbers its calls pass from argument `first` on (those on the stack) eight bytes wide, which a call without a prototype does not make them.
std::string whole_numbers_on_the_stack(std::string s, std::size_t first);
// A system call stub's number (`mov eax, N` before its `syscall`, in its first bytes) and its text written as the stub does it:
// the four register arguments taken and handed to the call of that number, whose result it gives back.
std::optional<std::uint32_t> system_call_number(ByteView code);
// A stub, the whole of it: the number, and the arguments it sets itself to an address (`lea r8, [rip + n]`: by the argument, from 0, how far
// from the stub's start).
struct SystemCall {
    std::uint32_t number = 0;
    std::map<int, std::int64_t> addresses;
};
std::optional<SystemCall> system_call(ByteView code);
std::string system_call_text(const std::string& text, std::uint32_t number, const std::map<int, std::uint64_t>& addresses = {});
// A stub's code as the procedure of the assembler's (ml64) it was, which gives the same bytes again. Empty: `code` does not begin with a stub and nothing else.
std::string system_call_procedure(const std::string& name, ByteView code);

// {name: number of arguments} for the functions in `names` that every call passes the same number of arguments to.
std::map<std::string, std::int64_t> call_counts(const std::map<std::string, std::set<std::int64_t>>& calls,
                                                const std::set<std::string>& names);

// The instruction a function's text defines by its C name (`int __cdecl _outp(...) {`: the C runtime's own, whose C can only call itself); empty: none.
std::string defined_port(std::string_view text);

}  // namespace cb::decompile::c_text
