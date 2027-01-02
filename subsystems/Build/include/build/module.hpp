// build/module.hpp -- build a whole module from its reconstruction, and check what came out.
//
//     ModuleBuilder builder(services);
//     Built b = builder.build("lzexpand.dll");        // b.image is the linked file
//     cb::out("{}\n", b.report());
//
// The per-function builds (build/functions) make a throw-away DLL to judge functions in: it has no data, no resources, no
// entry table of its own. This makes the module: the same decompiled functions, compiled the same way, plus the module's
// data as C (build/data), its resources compiled from `.rc` (build/resources) and its exports and imports
// (build/definitions), linked by CodeBreaker's linker into a 16-bit NE or 32-bit PE image. Then the image is checked against the
// original:
//
//     format      the same kind of file, library or program as the original
//     exports     every original export present, under the same ordinal and name
//     imports     nothing imported that the original does not import
//     resources   the same resources (build/resources compare)
//     runs        loaded in the emulator, each exported function is called with zero arguments and what it did is set
//                 beside what the original does
//
// What "built" means here, plainly: a function the compiler rejected is in the image as a stand-in that returns 0, and so
// is anything called that has no reconstruction; a module can link, export everything and still do little. The report
// counts both. The check is of the container, not of behaviour -- behaviour is what verify/ judges, one function at a time.
//
// Toolchain facts this relies on (each cost a failed build once):
//
//   * A program that is no tool of CodeBreaker's is started by full path: Windows searches the caller's PATH, not the environment handed to the tool.
//   * 16-bit: the C library to link is lib286/win/clib?.lib. lib286/clibl.lib one level up is an empty stub, and it is found
//     first if lib286 is on the library path before lib286/win.
//   * 16-bit: floating point needs -fpi87 (the emulator library lacks the fix-up symbols -fpi asks for, and -fpc does not
//     work in this build).
//   * 16-bit: a module is a library because the linker is told `format windows dll` -- that sets the header's library flag
//     without the stock start-up object, which wants a LIBMAIN. The header flag, not the file name, says what the original was.
//   * 16-bit: one segment holds 64 KB, and a near call cannot leave its segment, so each function is compiled into a code
//     segment named for the original segment it came from (-nt=). The compiler's own helpers (32-bit multiply and divide,
//     ...) then cannot be near either: the functions are compiled for the medium model (-mm: far code, near data) and linked
//     with the medium-model library.
//   * 16-bit: the data object is linked first, so it starts at offset 0 of the automatic data segment and the code's
//     offsets into it stay right.
//   * Linker symbols holding `@`, `?` or `$` are quoted (unquoted, `@` means "read a file").
//   * Exports are tied to the function at the export's address, and the entry point to the function at the original's
//     entry address; a library with no entry point is not loadable as one, so one whose entry was not reconstructed gets a
//     stand-in that reports success.
//
// What a build needs from its surroundings is given, not looked up (`Services`): where the corpus and the state are, the
// tools, the function builder and its cache, and the pieces of CodeBreaker that make a module's facts (the decompiled and
// made-compilable module, its interface, the origin of each function, the emulators and the gate that judges a rebuilt
// function). A test gives recorded answers.
#pragma once

// <windows.h> defines `near` and `far` as empty macros; this header's neighbours use them as names.
#ifdef near
#undef near
#endif
#ifdef far
#undef far
#endif

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "decompile/origin.hpp"
#include "decompile/data.hpp"
#include "build/calls_compared.hpp"
#include "build/definitions.hpp"
#include "build/functions.hpp"
#include "build/resources.hpp"
#include "core/arena.hpp"
#include "core/bytes.hpp"
#include "core/cli.hpp"
#include "core/ordered_map.hpp"
#include "core/core16_types.hpp"
#include "decompile/c_text.hpp"
#include "toolchain/asm/assembly.hpp"

namespace cb::build::module {

// Exported functions called when a built module is run.
inline constexpr std::size_t kRunLimit = 40;

// Where, in the original, a function is: a virtual address (32-bit) or segment and offset (16-bit).
using Address = std::variant<std::uint64_t, core16::SegOff>;

// ---- what a build found out ---------------------------------------------------------------------------------------------

// One exported function called with zero arguments in the built module and in the original.
struct RanExport {
    std::string name;
    std::string rebuilt, original;   // how each ended
    bool same = false;               // the same end and the same result
    std::optional<std::int64_t> result, original_result;
};

// The original's bytes the C of a code segment reads through CS, put in that segment, and the functions that read them.
struct CodeDataSegment {
    std::int64_t segment = 0;
    std::vector<std::string> readers;
};

// A function whose callers contradict how it is described: who removes its arguments.
struct Dispute {
    std::string function, who;
};

// A hole of a frame (the place of a function rebuilt from C) and what the function needed there.
struct FrameFit {
    std::string function;
    std::int64_t hole = 0, size = 0;
};

// The symbol a function's object defines and the object, relative to the build folder.
struct PublicSymbol {
    std::string symbol, object;
};

// A build and what was found out about it.
struct Built {
    std::filesystem::path original;
    std::string name;                                  // the file's name, lower case
    std::optional<std::string> kind;                   // the corpus's lane of the original: "pe", "ne" ...
    std::optional<std::filesystem::path> folder;       // where the build was made
    std::optional<std::set<std::string>> only_c;       // BuildOptions::only_c
    std::optional<std::filesystem::path> image;        // the linked file (nullopt: not linked)
    std::string error;
    std::size_t functions = 0;                         // in the module
    std::size_t with_text = 0;                         // given C by the decompiler
    OrderedMap<std::string, std::string> rejected;     // {function: why the compiler rejected it} -- stand-ins
    std::vector<std::string> absent;                   // called, but nothing reconstructed: stand-ins too
    OrderedMap<std::string, std::string> assembled;    // {function: why} rejected C, written as its own instructions
    OrderedMap<std::string, std::string> refused;      // {function: why} every one whose C the compiler rejected, whatever stands in its place
    std::size_t assembled_cleanups = 0;                // of these, the compiler's own: they clean up after a C++ exception, and nobody wrote them
    OrderedMap<std::string, std::string> assembly_refused;   // why a rejected function could not be
    std::vector<std::string> undefined;                // left unresolved in the image
    std::shared_ptr<const decompile::data::Data> data;
    std::string data_error;
    bool is_data_misplaced = false;                    // the image has its data, but not where the code expects it (data_error says how)
    std::vector<std::string> no_functions;             // 32-bit: taken for functions, and slots of the import address table: not built
    std::vector<std::string> left_out;                 // other pieces that could not be made: what, and why; the module is linked without them
    std::size_t near_across = 0, near_across_with_c = 0;   // 16-bit: near calls that reach what they name only across the end of 64K; those a function's C takes part in
    std::string checked_without;                       // what the check of its functions had to do without (Services::checks_lack)
    std::size_t lost_addresses = 0;                    // address constants in functions that could not be placed
    std::optional<resources::Rebuilt> resources;       // of writing and compiling them
    std::string entry;
    bool format_same = false;
    std::size_t exports_total = 0, exports_same = 0, exports_on_stand_ins = 0;
    std::vector<definitions::MissingExport> exports_missing;
    std::vector<definitions::Import> imports_extra;    // not in the original, sorted by their text
    std::size_t imports_original = 0, imports_built = 0;
    std::optional<bool> resources_same;                // nullopt: the original has none
    std::string resources_line;
    std::vector<RanExport> ran;
    std::set<Address> stand_in_addresses;              // where, in the original, the rejected functions are

    // What the builders add while they work.
    OrderedMap<std::string, std::string> gated;        // {function: how its C differs from the original}: rebuilt from instructions
    std::map<std::string, std::string> checked;        // {function that passed the gate: what it was judged on, as the checker says it}
    std::vector<CodeDataSegment> code_data;
    std::vector<Dispute> disputes;
    std::optional<std::string> contract_error;         // the call-contract check failed
    calls_compared::Compared calls;                    // 16-bit: what its functions from C can call, read beside the original's
    std::optional<std::string> gate_error;             // the gate could not run some functions
    std::vector<core16::SegOff> hidden;                // functions the description does not have
    std::vector<std::string> lead_ins;                 // 16-bit: object stems linked first into their segment, in order
    std::set<std::string> placed_c;                    // 16-bit: functions kept as C (a frame's pieces fit)
    std::set<std::string> moved_c;                     // 16-bit: functions moved to the segment beside theirs
    std::set<std::string> bound_names;   // 16-bit: far functions whose C only works in their own segment (it calls near ones, or reads the segment's bytes)
    std::map<std::uint32_t, std::uint32_t> code_data_size;   // 16-bit: a code segment -> how many bytes of its own its C reads (codebreaker_code_<n>)
    std::map<std::uint32_t, std::set<std::string>> code_data_readers;   // ... the functions whose C reads them
    std::map<std::uint32_t, std::string> code_data_in_place;   // ... the segments whose C reads them in the frame itself: the header for that
    std::set<std::uint32_t> code_data_placed;                // ... the segments whose frame has them in a hole
    std::set<std::string> fixed_c;   // functions rebuilt from C in a hole of a frame whose places are numbers in its assembly: none leaves its place
    // 16-bit: a far address kept as a number, "2:0040 to 6:0000" -> the symbol of the function that began there, and that place
    struct KeptNumber {
        std::string text, symbol;
        std::uint32_t segment = 0, offset = 0;
    };
    std::vector<KeptNumber> kept_numbers;
    std::vector<std::string> moved_numbers;   // those of them whose function is elsewhere in the image: they go to whatever stands there now
    std::map<std::pair<std::uint32_t, std::uint32_t>, std::string> mid_entries;   // 16-bit: (segment, offset) entered mid-run -> its label
    OrderedMap<std::string, std::string> resident_overflow;   // {function: why it cannot be C: no room below where a segment is cut, or in its 64K; or it needs a name that has no body}
    std::vector<FrameFit> frame_fit;
    std::string frame_why;                             // why a frame's pieces did not assemble back
    std::map<std::string, std::string> elsewhere_why;  // {function: why the compiler rejected its far copy}
    std::set<std::string> near_names;                  // near functions (a near one stays in its segment)
    std::map<std::int64_t, std::int64_t> resident_limit;   // {segment: where it is cut after start-up}
    bool byte_aligned_code = false;                         // the functions' objects are byte-aligned (-os): no pad byte before one at an odd place
    std::map<std::string, PublicSymbol> publics;       // {function: the symbol the linker sees}
    std::map<std::string, decompile::origin::Origin> origins;   // by function name
    std::optional<std::string> layout;                 // "segments renumbered: ..." when the segments differ
    std::map<std::int64_t, Bytes> carried_segments;    // 16-bit: the data segments the build carried that the module did not
    std::shared_ptr<Arena> l2_arena;                   // owns `l2`
    translate::ir::Node* l2 = nullptr;                 // the module as one L2 tree
    std::optional<std::string> carried_report;         // a build made in another process: its report as that process wrote it
    // 16-bit: the module's source form (build/source_form.hpp): where, the names it gives the build's placeholders, objects whose
    // making was not noted, and what checking it found ("" = the same image; nullopt = not checked)
    std::optional<std::filesystem::path> source_form;
    std::size_t source_renamed_imports = 0, source_renamed_functions = 0, source_renamed_globals = 0, source_named_parameters = 0, source_named_locals = 0;
    std::size_t source_structured_locals = 0; // local byte arrays the source form declares as the SDK's structures (source_form::structure_locals)
    std::size_t source_sdk_imports = 0;       // imports the source form declares with the SDK's types (source_form::sdk_import_declarations)
    std::size_t source_typed_variables = 0;   // variables the source form declares with the SDK's types (locals16::types)
    std::vector<std::string> source_missing;
    std::optional<std::string> source_check;

    Built() = default;
    // `kind_of` is the corpus's lane name of the original.
    Built(std::filesystem::path original, std::optional<std::string> kind_of);

    bool linked() const { return image && !image->empty(); }
    // What was found, as lines of text.
    std::string report() const;
};

// ---- the module as one L2 tree ------------------------------------------------------------------------------------------

// A 16-bit module as one L2 tree: a Module whose units are its functions in address order, each as it came back -- one
// rebuilt from C as its L2 document (its MethodDecl; else its name and place alone), one kept as its instructions as a
// MachineFragment: its place, length, why, and the assembly the build wrote for it (a run of them assembled as one file:
// the text on the first, the others `within` it). `assembled`: {name: why} (Built::assembled); `stems`: {name: object stem};
// `lengths`: {segment: bytes}, for the last function of each. The nodes are made in `arena`.
translate::ir::Node* module_document(Arena& arena, std::string_view module, const decompile::c_text::Module16& m,
                                     const OrderedMap<std::string, std::string>& assembled,
                                     const std::map<std::string, std::string>& stems, const std::filesystem::path& folder,
                                     const std::map<std::int64_t, std::int64_t>& lengths = {});
// A 32-bit module as one L2 tree: its functions in address order, each its L2 document placed by its address; one with no
// L2 (the decompiler could not make it) its name and place alone.
translate::ir::Node* module_document32(Arena& arena, std::string_view module, const decompile::c_text::Compilable32& m);

// The stem of an object from its C stem (`cstem` {name: stem}): the name that has it.
std::optional<std::string> name_of_stem(std::string_view stem, const std::map<std::string, std::string>& cstem);

// {name: why} for the functions of `module` that kept_as_asm.txt keeps as their instructions: C the gate passes that a run of
// the whole module showed wrong. The list is for those the decompiler cannot yet write right; each line goes when it can.
// `text` is the file's: lines of `module function why`, `#` starting a comment.
OrderedMap<std::string, std::string> kept_as_asm(std::string_view text, std::string_view module);

// A far pointer to one of the module's functions that the decompiler left as two plain stores -- a window class built on the stack, `lpfnWndProc` as
// `xStack_1a = 0x1587; xStack_18 = 0x684b;` (the offset and the selector the decompiler gives the function's segment) -- written as the function's address:
// `xStack_1a = (uint2)(uint4)(void __far *)&BEAR306; xStack_18 = (uint2)((uint4)(void __far *)&BEAR306 >> 16);`. As numbers they keep the function's
// ORIGINAL offset (the selector alone is fixed up), so a function rebuilt from C that lands elsewhere is registered at an address with other code, or the
// filler, behind it: BEAR306 and sub_25_0429 of USER, registered as window procedures that way, stopped the boot for that reason and no other.
// `lookup` gives the name of the far function whose address (selector << 16 | offset) is the value, or nothing. The two stores are consecutive lines, in either order.
std::string name_function_pointer_stores(std::string_view text, const std::function<std::optional<std::string>(std::uint64_t)>& lookup);
// `MK_FP(codebreaker_cs(), N)` or `MK_FP(((WORD)((DWORD)(void __far *)&F >> 16)), N)` where a far function begins at N of that segment (the
// current function's -- anchor "" -- or F's): that function's address, by its name.
std::string name_segment_function_pointers(std::string_view text,
                                           const std::function<std::optional<std::string>(std::string_view anchor, std::uint64_t offset)>& lookup);
// The parameters of a function (K&R heading) that hands on the address of one and sets others, volatile: they may be a block, which the compiler does not
// see (GDI's CreateRectRgn puts its four in the order of a RECT and passes `&a1`; the stores to a2, a3 and a4 were dropped as dead).
std::string keep_parameter_block(std::string text);
// A near pointer to a function kept in a word of the data by its number, set or compared (`g_9a44 = 0x282;`, `g_0526 == 0x14e5`): the function's name.
// `lookup` gives the near function a word called through has at that offset, or nothing.
std::string name_near_pointers(std::string_view text, const std::function<std::optional<std::string>(std::uint16_t word, std::uint16_t offset)>& lookup);
// A function's place left as a number where its segment is known, named (`lookup` as for name_segment_function_pointers): a variable set to it and passed beside the
// segment (USER's INITAPP: `iVar2 = 0x100d; ... KERNEL_67(iVar2,((WORD)((DWORD)(void __far *)&F >> 16)),3,0,a1)`), the number beside a copy of its own CS
// (`f(0x2293,unaff_CS)`), one compared with a comparison of the segment next to it (`p->f_20 != 0x6ca0 || (p->f_22 != <segment>)`), and a variable set to it and
// stored beside the segment (DEFRAG's sub_3_48DE: `*(WORD *)0x826 = in_AX;`).
std::string name_function_numbers(std::string_view text,
                                  const std::function<std::optional<std::string>(std::string_view anchor, std::uint64_t offset)>& lookup);
// `WORD unaff_DS = codebreaker_ds();` (and SS) kept from the top of a function: read where it is used instead, as `((WORD)codebreaker_ds())`, unless
// something else is put in it or its address is taken (real mode: the data segment moves while a call runs).
std::string read_segments_where_used(std::string_view text);
// A function that reads its caller's stack at BP and names no parameter (`codebreaker_stack(int2, 0xa)`), given a local: OpenWatcom makes no frame for one with neither,
// and BP was its caller's.
std::string frame_for_stack_reads(std::string_view text);
// `name`'s C and the module header without its __export: for a function the original does not export, though it begins as one that is
void not_exported(std::string& text, std::string& header, const std::string& name);
// The C of a function that asks a virtual device driver for service `number` (decompile::describe::driver_service): the call through the entry's pointer given the
// number, which goes in AX. Unchanged where the C is not that function's.
std::string service_asked(std::string_view text, std::uint16_t number);
// `(*(uint4 *)&a2) = p;` puts the far pointer's segment in a3, which the compiler, not told, goes on reading from a register: a3 is declared volatile.
std::string second_halves_reloaded(std::string_view text);
// Whether C text reaches below the return address by the original's frame -- a local of the original's layout, which the C keeps elsewhere:
// `codebreaker_entry_sp() + -6`, `codebreaker_entry_sp() + (int)0xfffa`, `codebreaker_entry_sp() + iVar20 + -0x2a` (a negative number in the sum that
// follows it). Its arguments, `codebreaker_entry_sp() + 2` and up, are where they were.
bool reads_original_frame(std::string_view text);
// Whether C text holds `offset` as a number: in hexadecimal or decimal, as the same 16 bits below 0 (`-30918` is 873Ah), or as the low half of a longer one.
bool holds_offset(std::string_view text, std::uint16_t offset);
// The same where the selector is already written as the segment of a function (the decompiler does that for a loader fix-up):
// `a = 0x1587; b = ((uint2)((uint4)(void __far *)&sub_10_009C >> 16));` -- the offset is then the offset of a function in sub_10_009C's segment, and is written
// as that function's address. `lookup(anchor, offset)` gives the far function at that offset of the anchor's segment, or nothing.
std::string name_function_offsets_beside_selectors(std::string_view text,
                                                   const std::function<std::optional<std::string>(const std::string& anchor, std::uint64_t offset)>& lookup);

// An original whose MZ header has DOS load the whole file (KRNL386: its real-mode start reads the NE header and the segments
// out of memory): ours says the same of ours.
void whole_file_image(const std::filesystem::path& original, const std::filesystem::path& image);

// ---- where a build asks the rest of CodeBreaker -------------------------------------------------------------------------

// A module made compilable, as the lane of its kind gives it.
struct Prepared {
    std::size_t functions = 0;                           // every function the module has
    std::shared_ptr<decompile::c_text::Module16> win16;  // a 16-bit Windows module
    std::shared_ptr<decompile::c_text::Compilable32> win32;
    std::optional<OrderedMap<std::string, std::string>> as_written;   // 16-bit: every function's C as it was before this build's rounds changed any
};

// How a call of an exported function in the emulator ended.
struct CallOutcome {
    std::string ended;                 // "ret", or what stopped it
    std::optional<std::int64_t> result;
};

// What the gate says of one function of a rebuilt module run beside the original's.
struct GateResult {
    enum class Verdict { Same, Divergent, Inconclusive };
    std::string name;
    Verdict verdict = Verdict::Same;
    std::string why;
};

// What the symbol tables name of a 16-bit module: an import by number by its exporting module's name ({MODULE, ordinal}: name, as
// the headers spell it), and a function by the name recovered for it ({"seg:off" as the function store writes it: name}).
struct ReadableNames {
    std::map<std::pair<std::string, std::uint32_t>, std::string> imports;
    std::map<std::string, std::string> functions;
    std::map<std::string, std::string> globals;   // the automatic data segment's variables by "segment:offset" (a symbol file's names)
    // an exported function's parameters as the SDK headers declare it ({the export's name: (type, name) in the header's order})
    std::map<std::string, std::vector<std::pair<std::string, std::string>>> parameters;
    // where each name is from, as `names` says it: {MODULE.ordinal or "seg:off": source}; {export: the header that declares it}
    std::map<std::string, std::string> sources;
    std::map<std::string, std::string> headers;
};

// A 32-bit module's code as assembly that gives the original's bytes back (source/pe_writer), a label on every instruction: `L<address>:`, `D<address>:`.
struct Assembly32 {
    struct Line {
        std::uint64_t at = 0;   // the label's address, or the last one's before it
        int section = 0;
        bool label = false;
        std::string text;
    };
    std::vector<std::string> prelude;   // the macros its instructions use
    std::vector<Line> lines;
    std::map<std::string, std::pair<std::string, std::string>> imports;   // {the label of an import's slot: (module, name or #ordinal)}
};

struct Services {
    // ---- the tools
    functions::FunctionBuilder* builder = nullptr;       // compiles, and keeps what compiles made
    functions::BuildCache* cache = nullptr;              // the shared build cache (may be null: nothing is kept)
    std::filesystem::path microsoft_compilers;           // the folder of Microsoft's compilers by version (msvc-2.0 ...), for `build --microsoft`
    // The source of a C++ program as Visual C++ 2 and 4 read it, {file name, text}; empty: it is none.
    std::function<std::vector<std::pair<std::string, std::string>>(const std::filesystem::path& module)> cpp_of_the_time;
    build::assembly::Prober* prober = nullptr;          // which instruction texts the assembler turns back into the original's bytes

    // ---- the corpus and the state
    std::function<std::optional<std::filesystem::path>(std::string_view name)> retail;        // a corpus name to its file
    std::function<std::optional<std::string>(const std::filesystem::path&)> kind_of;          // "ne", "pe" ...
    std::function<std::filesystem::path(std::string_view name)> build_folder;                 // <state>/build/<name>
    std::filesystem::path kept_as_asm_file;                                                  // build/kept_as_asm.txt

    // ---- what is known of a module
    // The module made compilable (decompiled, its C written, its facts), as the lane of its kind gives it.
    std::function<Prepared(const std::filesystem::path& module, const std::filesystem::path& work)> prepare;
    // A module's interface: its exports, imports, the names it calls itself.
    std::function<definitions::Interface(const std::filesystem::path&)> interface_of;
    // The origin (C or assembly, and why) of each function of a 16-bit module, by address; `by_va` names them.
    std::function<std::map<std::int64_t, decompile::origin::Origin>(const std::filesystem::path& module,
                                                                  const std::map<std::int64_t, std::string>& by_va)>
        origins16;
    // The starts of the functions the lane carves from a 32-bit module (for the address constants of its code).
    std::function<std::vector<std::uint64_t>(const std::filesystem::path&)> functions32;
    // A 32-bit module as assembly, for the functions C does not say (none given: they stay stand-ins).
    std::function<Assembly32(const std::filesystem::path&)> assembly32;
    // The functions of a 32-bit module whose C was not seen to behave as the original does: {start: why}. Each function is run beside the
    // original on the same inputs (the verifier's 32-bit lane), and what was found is kept while the function's C stays the same.
    // kLeavesAValue as the reason: only the value it comes back with was different, which its C does not give; the build looks whether anything reads it.
    static constexpr std::string_view kNotSeenRight = "its C is not seen to do what it does: ";              // what such a reason begins with,
    static constexpr std::string_view kTooLittleRan = "too little of it ran to say its C does what it does: ";  // ... and this one
    static constexpr std::string_view kLeavesAValue = "it leaves a value its C does not give, and a caller may read it";
    std::function<std::map<std::uint64_t, std::string>(const std::filesystem::path&)> unproven32;
    // The link lines (import statements) an object file of a 32-bit module needs for the imports its code calls.
    std::function<std::vector<std::string>(ByteView object, const std::filesystem::path& module, const std::set<std::string>& used)>
        import_lines32;

    // The names a person reads for a 16-bit module's placeholders (none given: the source form keeps the build's).
    std::function<ReadableNames(const std::filesystem::path& module)> readable_names;

    // ---- the checks
    // An exported function of a module loaded in the emulator, called with zero arguments. `beside`: the folder of the original, where the modules it imports from may lie.
    std::function<CallOutcome(const std::filesystem::path& module, std::string_view kind, const definitions::Export&, const std::filesystem::path& beside)> call_export;
    // The gate: the named functions of a 16-bit build run beside the original's, every call out answered alike on both sides.
    std::function<std::vector<GateResult>(const std::filesystem::path& module, const std::filesystem::path& folder,
                                          const std::vector<std::string>& names)>
        gate_check;
    // The calls of the functions of a built image beside the original's: {function: how its calls differ}. Throws when it cannot say.
    std::function<std::map<std::string, std::string>(const std::filesystem::path& module, const std::filesystem::path& folder,
                                                     const std::filesystem::path& image, const std::vector<std::string>& names)>
        gate_contract;
    // Everything the gate's verdicts depend on besides the module and the function (the checker, the emulators, the explorers
    // and their limits), as text: a verdict is kept by it.
    std::function<std::string()> gate_stamp;
    // What the checks of a module's functions, 16-bit or 32-bit ones, have to do without on this machine; empty: nothing.
    std::function<std::string(bool is_16)> checks_lack;

    // ---- running
    // A build made in a process of its own (several modules at once): the Built it made, or nullopt when processes cannot be started.
    std::function<std::optional<Built>(const std::string& module, const std::optional<std::filesystem::path>& outdir, bool call)> build_apart;
    // Where a module built in a project goes (Converted/<name>/build) and how the project is told of it.
    std::function<std::filesystem::path(const std::filesystem::path& module)> project_build_folder;
    std::function<void(const std::filesystem::path& module, const std::string& note)> record_build;
    // How many modules are built at once (the budget of the machine).
    std::function<int()> workers;
    // Where progress lines go (default: standard output).
    std::function<void(std::string_view)> log;
};

// Options of one build.
struct BuildOptions {
    std::optional<std::filesystem::path> outdir;         // where the built image is put, alone (the working files are under Services::build_folder)
    bool call = true;                                   // run the built module's exports beside the original's
    std::function<void(std::string_view)> log;           // default: Services::log
    // The functions already known to differ from the original ({function: how}); with them given the gate does not run
    // unless `gate` says so (it is how a build is repeated).
    std::optional<OrderedMap<std::string, std::string>> gated;
    bool gate = false;
    // 16-bit: the functions that an earlier round of this build wrote with their far pointers loaded late (their marks: load_late).
    std::set<std::string> late;
    // 16-bit: what an earlier round of this build prepared. The module's C is the same in every round; writing it again took longer than building it.
    std::shared_ptr<const Prepared> prepared;
    // 32-bit: the only functions that are C, the rest their own instructions (in the environment, as CB_ASM_KEEP_C, MSHTML's 2500 names are more than Windows takes).
    std::optional<std::set<std::string>> only_c;
    bool check_source = false;                          // 16-bit: make the source form in a copy and compare the image
};

// Whether a build in the round `now` that goes on with `next` would do the same once more, and so never end: no function is taken from the C that was
// not already, none is newly loaded late, and the gate runs as it did.
bool is_same_round(const BuildOptions& now, const BuildOptions& next);

// The builder. It holds no state of its own beyond the services: two builds may run at once.
class ModuleBuilder {
public:
    explicit ModuleBuilder(Services services) : services_(std::move(services)) {}
    const Services& services() const { return services_; }

    // Build a module whole. A 16-bit module's functions rebuilt from C are then each run beside the original's (the gate:
    // on their own, every call out answered alike on both sides); one that does not do what the original does is rebuilt from
    // its own instructions, and the module built again (Built::gated). CB_NO_GATE=1 leaves them. UsageError for a module that is
    // not in the corpus or is of a kind that is not linked whole here.
    Built build(std::string_view module, const BuildOptions& options = {}) const;

    // Several modules built side by side, as many at once as the machine's budget, the largest first, in the order given.
    std::vector<std::pair<std::string, Built>> build_many(const std::vector<std::string>& modules,
                                                          const std::function<std::optional<std::filesystem::path>(const std::string&)>& outdir_of = {},
                                                          bool call = true) const;

    // The two linkers: link `m` (compiled with the platform's tools) into a file in `folder`; the path, or nullopt when nothing was
    // linked (`b.error` says why). They fill `b`.
    std::optional<std::filesystem::path> build16(Built& b, const std::filesystem::path& original, const decompile::c_text::Module16& m,
                                                 const std::filesystem::path& folder) const;
    std::optional<std::filesystem::path> build32(Built& b, const std::filesystem::path& original, const decompile::c_text::Compilable32& m,
                                                 const std::filesystem::path& folder) const;

    // Compare the linked image with the original: format, exports, imports, resources.
    void check(Built& b) const;
    // Call the built module's exported functions in the emulator, and the original's beside.
    void run(Built& b, std::size_t limit = kRunLimit) const;

    // {function: how it differs} when the gate's verdict is kept for every function the module has as C text (the last build's
    // set, recorded with it), else nullopt.
    std::optional<OrderedMap<std::string, std::string>> gate_known(const std::filesystem::path& module,
                                                                   const decompile::c_text::Module16& m) const;
    // {function: how it differs} for the named functions rebuilt from C, each run beside the original's. A function's verdict is kept
    // by what makes it: the original module, the function's C and the header it compiles with, the compiler and its options, and the
    // checker; a function the same as in an earlier build is not run again. `not_run` takes the ones the gate gave no verdict for,
    // `passed` what each that agrees was judged on (Built::checked; also in the folder's checked.txt).
    OrderedMap<std::string, std::string> gate(const std::filesystem::path& module, const std::filesystem::path& folder,
                                              const std::vector<std::string>& names, const decompile::c_text::Module16& m,
                                              std::vector<std::pair<std::string, std::string>>* not_run = nullptr,
                                              std::map<std::string, std::string>* passed = nullptr) const;
    // Of the functions that differ, the ones OpenWatcom may only have made fault, by loading a far pointer into ES before the original does: written with their
    // far pointers volatile (late_pointers, module_gate.cpp), to be built and run once more. They are taken from `differ`; `marks` takes a mark of each, for
    // the next round of this build. The cache only keeps the marks for the builds after it.
    std::vector<std::string> load_late(decompile::c_text::Module16& m, OrderedMap<std::string, std::string>& differ, std::set<std::string>& marks) const;
    // The functions an earlier round or build wrote so, written so again.
    void written_late(decompile::c_text::Module16& m, const std::set<std::string>& marks = {}) const;
    // The functions the description says otherwise of than their callers do, who removes the arguments: a report, never an error
    // (a failure is one entry "(not checked)").
    std::vector<Dispute> disputes(const decompile::describe::NeDescription& d) const;

    // `build <module>... [--out DIR] [--no-run]`
    cli::Command command() const;

private:
    Services services_;
};

}  // namespace cb::build::module
