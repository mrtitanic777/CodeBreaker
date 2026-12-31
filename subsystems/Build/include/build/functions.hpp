// build/functions.hpp -- compile a module's reconstructed functions and link a DLL from them.
//
// One builder for every kind of module:
//
//     FunctionBuilder builder({.cache = &cache});
//     Built16 b = builder.build16(tools16, {.header = h, .texts = texts, .order = order, .imports = imports, .outdir = dir});
//     Built32 b = builder.build32(tools32, {...});
//     BuiltPowerPc b = builder.build_powerpc(ppc_tools, header, texts, order, externs, outdir, base);
//         where    {function name: where it is in the DLL} -- (segment, offset) for 16-bit, an address for 32-bit
//         dropped  {function name: why the compiler rejected it}, in the order of `order`
//
// Each function is compiled on its own, against a header that declares every function's convention and result. A
// function the compiler rejects cannot take others with it, it is known exactly which one failed and why, and the
// compiles run side by side. A rejected function is replaced by a stand-in with the same signature, so its callers
// still link (a match for such a caller is then marked as weaker: it ran against a stand-in).
//
// A 16-bit DLL is linked without the C runtime's start-up and with string constants in the code segment, so it has no
// data of its own: when it is run for judging, its data segment is given the original module's data and every global
// is then where the original had it.
//
// What a build needs from its surroundings is given, not looked up: the tools (where OpenWatcom is, its environment)
// in `Tools16`/`Tools32`/`PowerPcTools`, a cache for what compiles made in `BuildCache`, and the format knowledge the
// 32-bit link needs (a PE's exports, an OMF object's publics, which imports an object uses) as functions in `Tools32`.
// A FunctionBuilder holds what used to be module-level tables: the header each build folder was compiled against, the
// objects an engine has already made (`serve`), the digests of the last build of a folder.
#pragma once
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <span>
#include <utility>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "core/process.hpp"
#include "core/bytes.hpp"
#include "core/ordered_map.hpp"
#include "core/parallel.hpp"

namespace cb::build::functions {

using Env = std::map<std::string, std::string>;               // environment variables added to the inherited ones
using Texts = std::unordered_map<std::string, std::string>;   // {function name: its C text}; looked up, never iterated
using ExtraFlags = std::map<std::string, std::vector<std::string>>;   // {function name: switches of its own}
using Reasons = OrderedMap<std::string, std::string>;         // {function name: why}, in the order the functions were given

// ---- constants ------------------------------------------------------------------------------------------------------

// Medium model (far code, near data), as the module build has it: the C runtime's helpers (long multiply, divide,
// shifts) are then called far, so a function reaches them from whichever physical segment the linker packs it into.
// -ecd: a function declared without a convention is __stdcall, the decompiler's default. -j: char is signed, as the
// decompiler means it (OpenWatcom's own is unsigned, and a byte compared with -1 never matched).
// With CB_WINCOMPILER=1 WinCompiler's own generator takes the functions (-zmsc: build/codegen16), and long_routines_source's routines are linked in.
// CB_OWN_FRONT=1 has them compiled by its own front end too (own_front.hpp).
// CB_WINCOMPILER_OD=1 beside either: without optimization, for a module that was made so.
const std::vector<std::string>& cflags16();
bool with_wincompiler();
bool without_optimization();
// What makes the programs here, for the keys and stamps of all that is kept: for each tool a digest of its sources. Only what takes part counts:
// a change to x86cc makes nothing again that our own compiler made.
struct MadeOf {
    bool is_own = false;                 // our own compiler reads the C (own_front::wanted), not x86cc
    bool has_own_generator = false;      // with_wincompiler
    std::string x86cc, compiler, assembler;
    std::string linker;                  // which one, too: CB_WLINK
    static MadeOf this_program();
};
// For the settings a kept verdict depends on: which of our compilers makes the code, " made by ...". Empty for x86cc's code.
std::string made_by(const MadeOf& tools = MadeOf::this_program());
// ... and which linker makes the program of it, " linked by ...".
std::string linked_by(const MadeOf& tools = MadeOf::this_program());
// The compiler itself: where it is not ours, wcc (the file) and the x86cc that does its work.
std::string compiler_stamp(const std::filesystem::path& wcc, const MadeOf& tools = MadeOf::this_program());
// The compiler built into this program that takes the place of `exe` (wcc, wcc386); empty where `exe` itself runs.
std::string built_in_compiler(const std::filesystem::path& exe, const MadeOf& tools = MadeOf::this_program());
// Those of 32-bit builds, for the C as the decompiler means it (c_text::cflags). With CB_WINCOMPILER=1 our own generator takes the functions here
// too, for size (-zmss: build/codegen32), and library_routines32_source's routines are linked in.
const std::vector<std::string>& cflags32();
// The PowerPC compiler's options.
const std::vector<std::string>& cflags_powerpc();
// The x64 compiler's: the same, for Visual C++'s x64 cl.
const std::vector<std::string>& cflags_x64();
const std::vector<std::string>& cflags_x64_clang();   // (the same for clang in cl.exe's place, and what it must be told besides)

// ---- texts ----------------------------------------------------------------------------------------------------------

// The declaration of the function a text defines (everything before its body).
std::string prototype(std::string_view text);
// A definition with the same signature that does nothing.
std::string stand_in(std::string_view text);
// A C++ method's text is named `Class::member` (build_msvc compiles it as C++, and finds it in the link map by its decorated
// name, which starts with member_symbol_prefix: `ns::Shape::vf2` is `?vf2@Shape@ns@@`).
bool is_member_name(std::string_view name);
std::string member_symbol_prefix(std::string_view qualified);
// A method's stand-in: stand_in's, with the linker's alternate name of the method kept (`#pragma comment(linker,
// "/ALTERNATENAME:...")`), so C that calls it by its C name still links.
std::string stand_in_member(std::string_view text);
// The C name behind a linker symbol (`_NAME@8`, `NAME_`, `_NAME`).
std::string plain_symbol(std::string_view symbol);
// The options one function's text asks for on top of the module's: the Windows prologue for an export, the frame kept
// for a function that reads where SP stood on entry.
std::vector<std::string> adjust_flags(std::span<const std::string> cflags, std::string_view text);

// ---- objects --------------------------------------------------------------------------------------------------------

// An OpenWatcom object kept from a run in another folder, as the tool writes it run in `folder`; nullopt when that
// cannot be said (then the tool is run). wasm and wcc name the source by its full path (THEADR: <the folder they ran
// in>\<stem>.asm or .c) and, in their dependency records (COMENT class E9h), each file they read with its date: the
// folder named is the one of now, the date that of the file there now (written before this is asked), and every
// record's checksum again as the tool makes it.
// `in_memory`: the folder's files are kept in memory (FunctionBuilder::keep_in_memory), so a source that is not there was made now.
std::optional<Bytes> omf_here(ByteView object, const std::filesystem::path& folder, bool in_memory = false);
// A tool's message as the build cache keeps it: the folder it ran in (which a message may name) as a mark, put back
// by message_here.
Bytes message_kept(std::string_view message, const std::filesystem::path& folder);
// message_kept's message, naming `folder` as the tool run there names it.
std::string message_here(ByteView kept, const std::filesystem::path& folder);
// A digest (lowercase hex SHA-1) of what a compiled object file IS -- its code, data, the places to patch and the names
// it defines and refers to -- and of nothing else: not the source file's name or date, nor the compiler's notes. Two
// compilations that give the same machine code give the same digest, whatever was changed in the source to no effect.
// nullopt when there is no file.
// A function's symbol whose plain name is in `labels` counts as its label there: a function given another name is the same code.
using Labels = std::map<std::string, std::string, std::less<>>;   // {plain name: what stands for it}
std::optional<std::string> object_digest(const std::filesystem::path& object, const Labels& labels = {});
std::string object_digest(ByteView object, const Labels& labels = {});

// ---- the compilers and what they leave behind -----------------------------------------------------------------------

struct Compiler {
    std::filesystem::path exe;
    Env env;   // added to the environment the compiler runs in (INCLUDE, WATCOM, PATH ...)
    // 16-bit Windows: the text is compiled, and kept, in the period's spelling (decompile/period16: WORD, not uint2); the header
    // the functions include is then the period's too (period16::header)
    bool period16 = false;
};

// What the build remembers between runs, by content: compiled objects and flow checks. Given by whoever owns the
// shared cache; a FunctionBuilder without one compiles everything it is asked.
class BuildCache {
public:
    virtual ~BuildCache() = default;
    virtual std::optional<Bytes> get(std::string_view kind, std::string_view key) = 0;
    virtual void put(std::string_view kind, std::string_view key, ByteView value) = 0;
};

// How one object of a build was made: the tool ("wcc", "wasm" -- the program's file stem), the options it was given, the
// source file (relative to the folder the tool ran in) and that file's text as it was when the object was made, and the folder
// the tool ran in.
struct MadeObject {
    std::string tool;
    std::vector<std::string> flags;
    std::string source;
    std::string text;
    std::filesystem::path cwd;
    bool by_own_front = false;   // wcc's and wcc386's place was taken by WinCompiler's own compiler (own_front.hpp)
};

// What compiling one function came to.
struct CompileOutcome {
    std::string why;      // empty on success, else the compiler's first error (with the line it is about)
    bool keepable = true; // whether the outcome may be remembered: a rejection with a line is; a compiler that fell over is not
};

// Compile one function, running the compiler (no cache). `cflags` are already adjusted (adjust_flags). On success the
// object is at <outdir>/<stem>.obj. A compiler that runs longer than `timeout` is killed and the function counts as
// rejected.
CompileOutcome run_compile(const Compiler& cc, std::span<const std::string> cflags, const std::filesystem::path& outdir,
                           std::string_view stem, std::string_view text,
                           std::chrono::milliseconds timeout = std::chrono::minutes(10));
// The variables a function reads that nothing in it ever sets, as the compiler sees them (W200, its flow check, which
// the build's -w0 keeps quiet), sorted, without the cache. One the decompiler made up -- a register on entry
// (`in_AX`, `unaff_ES`), or a stack slot it split off from a buffer whose address it passes on (`iStack_1b` beside
// `axStack_34`) -- is a value the original got from somewhere this C does not: what it reads is whatever is there.
std::vector<std::string> run_never_set(const Compiler& cc, std::span<const std::string> cflags,
                                       const std::filesystem::path& outdir, std::string_view stem, std::string_view text);

// ---- every function -------------------------------------------------------------------------------------------------

// One folder of compile_groups.
struct Group {
    std::vector<std::string> cflags;
    std::vector<std::string> order;   // the functions to compile, in this order
    std::filesystem::path outdir;
};
// One folder's outcome.
struct Compiled {
    std::map<std::string, std::string> stems;   // {name: object file stem}; a function that could not even be stood in for is absent
    Reasons dropped;                            // {name: why it was rejected}
};

// ---- what a build is given ------------------------------------------------------------------------------------------

// OpenWatcom's 16-bit Windows tools.
struct Tools16 {
    Compiler wcc;
    std::filesystem::path wlink;
    std::filesystem::path wasm;       // assembles the interrupt helpers
    std::filesystem::path lib_dir;    // OpenWatcom's 16-bit Windows libraries
    // The assembler text of the routines the interrupt helpers call (decompile/c_text interrupt_routines).
    std::function<std::string(const std::set<int>& vectors)> interrupt_routines;
};

// OpenWatcom's 32-bit tools, and the knowledge of formats the link needs.
struct Tools32 {
    Compiler wcc;
    std::filesystem::path wlink;
    std::filesystem::path wasm;                      // assembles the jumps into the original
    std::vector<std::string> link_head;              // the link lines that follow `option undefsok` (the base address ...)
    std::vector<std::string> runtime_lines;          // the link lines for the C runtime
    // The link lines (import statements) an object file needs for the imports its code calls.
    std::function<std::vector<std::string>(ByteView object)> import_lines;
    // The names an OMF object file defines (its PUBDEFs), in the order it lists them.
    std::function<std::vector<std::string>(ByteView object)> publics;
    // The image base of the linked DLL and its exports {name: RVA}.
    struct PeExports {
        std::uint64_t image_base = 0;
        std::map<std::string, std::uint32_t> rvas;
    };
    std::function<PeExports(const std::filesystem::path& dll)> exports;
};

// The Xbox 360 SDK's PowerPC compiler and linker.
struct PowerPcTools {
    std::filesystem::path cl, link, lib;
};

// Visual C++'s x64 compiler and linker (Hostx64/x64), or LLVM's (`clang`: clang and lld-link, which every system has): no library is
// linked, the rebuilt image reaches the original for the rest.
struct X64Tools {
    std::filesystem::path cl, link;
    bool clang = false;
};

// A build with a Microsoft compiler and linker: the tools, the compiler's options, the linker's options of the machine, the library
// linked last (none: empty), and the kind of object the cache keeps the compiles under.
struct MsvcBuild {
    std::filesystem::path cl, link, lib;
    std::vector<std::string> cflags;
    std::vector<std::string> link_flags;
    std::string key;
    // A C++ program: every function compiled as C++ (each text binds its C name to itself: decompile/c_text as_cpp_function); a
    // function the compiler rejects is repaired where it names the type it wanted (cpp_repair) and compiled again, and one it
    // still rejects is compiled as the C it was. Otherwise only a method (`Class::member`) is C++.
    bool cplusplus = false;
    // clang in Visual C++'s place: its errors are read as cl.exe's (clang_errors_as_cl), and what it calls on its own (memcpy for a
    // structure's copy) is linked, as no library is.
    bool clang = false;
};

// What clang wrote with each error said as cl.exe says it: `f.c(3,5): error: assigning to 'T' from incompatible type 'S'` is
// `f.c(3) : error C2440: '=': cannot convert from 'S' to 'T'` (which cpp_repair reads); any other is `error clang: what`.
std::string clang_errors_as_cl(std::string_view log);

// A C++ function's text with a cast where the compiler said a value could not be given as the type it wanted: `{line, "C2440:
// '=': cannot convert from 'A' to 'T'"}` (or 'initializing', 'return') makes that line's statement `lhs = (T)(rhs);` (`return
// (T)(value);`). Nothing when no error is one it can repair.
std::optional<std::string> cpp_repair(std::string_view text, std::span<const std::pair<std::size_t, std::string>> errors);
// The C a C++ function's text was (as_cpp_function undone): its C name not bound, `(*)(...)` back to `(*)()`.
std::string cpp_as_c(std::string_view text);

struct Import16 {
    std::string module;
    std::uint32_t ordinal = 0;
    std::string name;   // (imported by name: used in the ordinal's place)
};

struct SegmentOffset {
    std::uint16_t segment = 0;
    std::uint32_t offset = 0;
    friend bool operator==(const SegmentOffset&, const SegmentOffset&) = default;
};

struct Build16Input {
    std::string header;
    const Texts& texts;
    std::vector<std::string> order;
    std::map<std::string, Import16> imports;          // {symbol: (module, ordinal)}, imported by name sorted
    std::set<std::string> pascal_imports;                     // imports the header declares __pascal: the symbol is NAME, not _name
    std::filesystem::path outdir;
    std::map<int, Bytes> segments;                    // {segment: bytes}: other segments the code reads from
    std::optional<int> jobs;
    // {name: the number of the original's segment the function is in}: the functions of one segment are put in one
    // segment again. A segment holds 64K at most, and functions of one segment call each other near, of different ones
    // far -- as in the original.
    std::map<std::string, int> code_segment;
    std::set<int> interrupts;                         // the software interrupts the texts take
    // {segment: C}: the original's data its functions read through CS, compiled into that code segment.
    std::map<int, std::string> code_data;
    // {segment: bytes}: the original's whole segment, put at the start of the rebuilt one -- for C that still reads its
    // code segment at the original's offsets, so that what it reads there is what the original has; the functions come
    // after it. Left out again when the segment would not fit.
    std::map<int, Bytes> code_image;
    std::map<std::string, std::string> labels;        // {name: its place in the original}: what stands for the name in Built16::objects
};

struct Build32Input {
    std::string header;
    const Texts& texts;
    std::vector<std::string> order;
    std::filesystem::path outdir;
    std::vector<std::string> cflags;                  // the module's
    std::optional<int> jobs;
    // {name: address} in the original: where a function the build lacks is jumped to (the original's code is in memory
    // beside the rebuilt image whenever that is run).
    std::map<std::string, std::uint64_t> originals;
};

// What a 16-bit build answers: the DLL (nullopt: nothing was linked), where each function is, and why each rejected
// one was (a link that failed gives every function that was not rejected the linker's reason).
struct Built16 {
    std::optional<std::filesystem::path> dll;
    std::map<std::string, SegmentOffset> where;
    Reasons dropped;
    std::map<std::string, std::string> objects;   // {name: digest of its compiled code}, a stand-in's marked as such
};
struct Built32 {
    std::optional<std::filesystem::path> dll;
    std::map<std::string, std::uint64_t> where;
    Reasons dropped;
    std::map<std::string, std::string> objects;   // {name: digest of its compiled code}, a stand-in's and one left to the original's marked as such
};
using BuiltPowerPc = Built32;

struct BuilderOptions {
    BuildCache* cache = nullptr;           // not owned; may be null
    parallel::WorkerPolicy workers;        // how many compiles run at once, unless a build says
};

// What the engine already made (function.object, function.never_set): while the link runs, compile() and never_set()
// of a function with the header, options and text such a fact was made from answer it, and the compiler is not started.
struct ServedObject {
    std::string error;   // the compiler's first error (empty when it made the object)
    Bytes object;        // the object, when there is no error
};
struct ServedCounts {
    std::int64_t served = 0;
    std::int64_t compiled = 0;
};

class FunctionBuilder {
public:
    explicit FunctionBuilder(BuilderOptions options = {});
    FunctionBuilder(const FunctionBuilder&) = delete;
    FunctionBuilder& operator=(const FunctionBuilder&) = delete;
    ~FunctionBuilder();

    // ---- the header a folder is compiled against ----
    // The key of a header's text (what compiles in a folder are remembered under).
    static std::string header_digest(std::string_view header_text);
    // Write <outdir>/m.h and note its key.
    void write_header(const std::filesystem::path& outdir, std::string_view header_text);
    // Note the key of a header written by the caller.
    void set_header_key(const std::filesystem::path& outdir, std::string key);
    std::optional<std::string> header_key(const std::filesystem::path& outdir) const;

    // ---- a folder whose small files stay in memory ----
    // From now on what is compiled in `folder` with `cc` leaves no source and no object on the disk: thousands of small files, each
    // opened and searched by the computer's virus scanner, cost more than compiling them. Read an object with object(), link with
    // run_linker(). What an earlier build left there of the same names is removed. False, and the files are written as ever: a compiler
    // or linker that is a program of its own (CB_WCC=exe, CB_WLINK=exe), one whose cases are captured, or CB_BUILD_FILES=1 (to look at them).
    bool keep_in_memory(const Compiler& cc, const std::filesystem::path& folder);
    // Forget such a folder's objects (done with it; what is compiled there next is written to the disk again).
    void release_memory(const std::filesystem::path& folder);
    // An object's bytes, from memory or the disk. Throws IoError when there is none.
    Bytes object(const std::filesystem::path& object) const;
    // Run the linker in `folder`, given the objects kept in memory for it.
    process::ProcessResult run_linker(const std::filesystem::path& linker, std::span<const std::string> args, const std::filesystem::path& folder,
                                      const Env& env, std::chrono::milliseconds timeout);
    // Write the sources of what was compiled in `folder` (made()) there, for a reader of the disk.
    void write_sources(const std::filesystem::path& folder) const;

    // ---- compiling one function ----
    // What a compiler reads besides its command line and the source, by content: the program's bytes, the headers it
    // may include (every file of the INCLUDE folders) and the environment variable of options it reads too (OpenWatcom's
    // WCC, WASM). A cache key; worked out once per compiler.
    std::string tool_inputs(const Compiler& cc, std::string_view options_variable);
    // Compile one function: <outdir>/<stem>.obj, or the compiler's first error ("" on success). What the engine served
    // answers first; then what the cache has; then the compiler runs (and what it makes is kept).
    std::string compile(const Compiler& cc, std::span<const std::string> cflags, const std::filesystem::path& outdir,
                        std::string_view stem, std::string_view text);
    // run_compile, kept in the cache (kind "objects"). `cflags` are already adjusted. The key is every input of the
    // object: the compiler, its INCLUDE headers and its WCC variable (tool_inputs), the options, the header m.h the
    // function includes (`header_key`), the function's text, and the stem (the object names its source file, stem.c,
    // and an error names it too). The object also carries m.h's date (the compiler's dependency record), which is not an
    // input of what is linked: a kept object has the date of the first compile. Without a header key nothing is kept.
    CompileOutcome compile_kept(const Compiler& cc, std::span<const std::string> cflags, const std::filesystem::path& outdir,
                                std::string_view stem, std::string_view text, const std::optional<std::string>& header_key);
    // run_never_set, answered from what the engine served, then kept in the cache (kind "never_set").
    std::vector<std::string> never_set(const Compiler& cc, std::span<const std::string> cflags,
                                       const std::filesystem::path& outdir, std::string_view stem, std::string_view text);
    std::vector<std::string> never_set_kept(const Compiler& cc, std::span<const std::string> cflags,
                                            const std::filesystem::path& outdir, std::string_view stem, std::string_view text,
                                            const std::optional<std::string>& header_key);

    // ---- what the engine already made ----
    // The key a fact is served under: the header key, the options and the text it was made from.
    static std::string served_key(std::string_view header_key, std::span<const std::string> cflags, std::string_view text);
    // Offer objects (by served_key) and flow checks to the next compiles; calls nest, and the last unserve() takes it all
    // back.
    void serve(const std::map<std::string, ServedObject>& objects,
               const std::map<std::string, std::vector<std::string>>& never_sets);
    void unserve();
    ServedCounts served_counts() const;

    // ---- every function ----
    // Compile every function of `order` into `outdir`. `more` gives switches of a function's own.
    Compiled compile_all(const Compiler& cc, std::span<const std::string> cflags, std::string_view header, const Texts& texts,
                         std::span<const std::string> order, const std::filesystem::path& outdir,
                         std::optional<int> jobs = std::nullopt, const ExtraFlags& more = {});
    // compile_all for several folders at once, every function of every folder in the one pool, so that a segment of a
    // few functions does not leave the compilers idle while the largest ends. One Compiled for each group.
    std::vector<Compiled> compile_groups(const Compiler& cc, std::string_view header, const Texts& texts,
                                         std::span<const Group> groups, std::optional<int> jobs = std::nullopt,
                                         const ExtraFlags& more = {});

    // ---- building a DLL ----
    // Throws UsageError when the compiler or linker is not set up (exe paths empty or missing).
    Built16 build16(const Tools16& tools, const Build16Input& in);
    Built32 build32(const Tools32& tools, const Build32Input& in);
    // `externs` are the names of functions outside the module (imports): each gets a place of its own in the image, so a
    // call to it can be seen when the image is run. The result's `where` has the functions and the externs.
    BuiltPowerPc build_powerpc(const PowerPcTools& tools, std::string_view header, const Texts& texts,
                               std::span<const std::string> order, std::span<const std::string> externs,
                               const std::filesystem::path& outdir, std::uint64_t base, std::optional<int> jobs = std::nullopt);
    // An x64 module's functions, one object each, linked into one DLL at `base` (fixed there: it is run beside the original).
    // `cplusplus`: the program was written in C++ (MsvcBuild::cplusplus).
    BuiltPowerPc build_x64(const X64Tools& tools, std::string_view header, const Texts& texts, std::span<const std::string> order,
                           const std::filesystem::path& outdir, std::uint64_t base, std::optional<int> jobs = std::nullopt,
                           bool cplusplus = false);
    // What both are: every function compiled on its own by a Microsoft compiler, the rejected ones replaced by stand-ins, `externs`
    // each a function of its own that does nothing, and one DLL linked at `base`.
    BuiltPowerPc build_msvc(const MsvcBuild& tools, std::string_view header, const Texts& texts, std::span<const std::string> order,
                            std::span<const std::string> externs, const std::filesystem::path& outdir, std::uint64_t base,
                            std::optional<int> jobs = std::nullopt);


    // ---- how each object was made (for the recipe of a module's source form) ----
    // The last time an object was made, it was made by `made` (compile() notes its own; the assembler and the build note the
    // rest). Kept by the object's path for as long as the builder lives.
    void note_made(const std::filesystem::path& object, MadeObject made);
    std::optional<MadeObject> made(const std::filesystem::path& object) const;

private:
    void note_compiled(const Compiler& cc, std::span<const std::string> flags, const std::filesystem::path& outdir, std::string_view stem,
                       std::string_view text);
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace cb::build::functions
