// verify/lanes/win32.hpp -- what is particular to reconstructing a 32-bit Windows module: the 32-bit judge lane.
//
// The module is decompiled and made compilable (decompile/c_text), every function is compiled with WinCompiler and one DLL linked
// (build/functions), and each function is run beside the original in the 32-bit emulator (emulate/emulator, Unicorn) and compared
// (verify/compare): how the run ended, the calls into imports and their arguments, the result, the memory left changed outside the
// function's own frame, the stack, the saved registers, and the instructions that ran.
//
// What runs a function and how it is called is fixed here -- the stdcall convention with four arguments that every function is given
// (its real count is not known), or the first one or two in ECX and EDX for a member function (the decompiler says which). The
// rebuilt DLL is mapped beside the original in the same memory, so a global is the same storage for both and a call through a pointer
// the original holds still lands in the original; the rebuilt side's own statics (a compiler temporary, a register's stand-in) are
// left out of the comparison, and an argument that points into its image is compared as "somewhere in the image".
//
// The inputs are the fixed ones (`vectors`, then `confirm_vectors` for a body that matched on all of them), those aimed at the
// constants and globals the function's own code tests (`directed_vectors`), and those found by following the original's run
// symbolically path by path (`explore_vectors`: the lifter of emulate/pcode, the shadow of emulate/native_shadow, the solver of
// verify/concolic) or, where there is no lifter, guessed from the comparisons it makes (verify/guided).
//
// A run is a pure function of the module's bytes, the function and the input, so the original's fingerprints are kept across
// rebuilds (lane_common::remembered). The rebuilt side's are not.
//
// What the lane needs of its surroundings is given to it (`Services`): the decompiler's services, the function builder and the
// 32-bit tools, how the emulator finds modules and how many arguments an import takes, the flat thunk stubs of a module, the lifters,
// and where fingerprints are kept. A `Kind` (kind.hpp); the registry is told by `traits()` that a verdict is per function.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <vector>

#include "build/functions.hpp"
#include "decompile/c_text.hpp"
#include "emulate/emulator.hpp"
#include "emulate/pcode.hpp"
#include "verify/compare.hpp"
#include "verify/concolic.hpp"
#include "verify/guided.hpp"
#include "verify/lane_common.hpp"
#include "verify/lanes/kind.hpp"
#include "verify/reconstruct.hpp"

namespace cb::formats::pe_functions {
class PeCarve;
}
namespace cb::platforms {
class Decoder;
}

namespace cb::verify::lanes {

class Win32Lane final : public Kind {
public:
    // Bump when what a verdict depends on changes. 13: one build per batch; bodies the compiler rejects are dropped by name. 24, 25: a
    // rebuild stopped at the step limit where the original returned is run again with `kRoom`. 43-45: striped objects, globals with
    // values of their own, the original's data filled with pads. 46: an original cut off at the limit is matched by the calls it made,
    // the rebuild given `kRoom`. 47: the branch tracer enters a flat thunk's stubs as the fingerprint runs do. 48: branch-guided inputs
    // found path by path (Shadow32, verify/concolic), a verdict's limits saying paths=N / paths-all. 49: a 64-bit result is compared
    // whole (EDX too) and a floating-point one by ST0, where the declaration says the function returns one. 50: the stack stays 32-bit after a
    // segment register is loaded (core/unicorn_api). 51: what an import gives back through a pointer is gone for the next run (it stayed in the
    // kept machine, so a run depended on those before it). 52: a landing pad holds its own address, so a call through an object's table of methods lands
    // on a pad too, with the arguments it was given, as many as the module's code says (it went to C3C3C3C3h, and a method that calls another was never judged);
    // a run cut off is a limit only where it got to code no finished run did.
    // 53: a function found different is judged again with the calls of others found different going to the original's (with_originals); an allocation
    // gives memory, in inputs of their own. 54: each of the first calls a run answers can have an answer of its own, and give values back through pointers to
    // local variables; what is called in place of a function found different gets nothing in EAX, ECX and EDX but its arguments; the coverage is that of the
    // runs that returned; an input the original itself does not settle (it reads what nothing gave) is no observation.
    // 56: a function that hands its call on to a driver (KERNEL32's gate) is entered as an import, with the arguments each call has.
    // 58: a function with a `__try` is also run with exceptions raised in it, its handlers with it (emulate/exception_run).
    // 60: a rebuild is also run with other values on the stack nothing has written; one that follows them where the original does not is different.
    // 62: a call that fills a structure (GetClientRect, GetTextMetricsA) does so in every run, with other values each time.
    // 63: an import that removes no arguments (wsprintfA) removes none where its caller does so a few instructions later.
    // 64: a run ends where it goes to the last page of the addresses (a jump back past address 0 ended it or not, by the time of day).
    // 65: C that gives no value where a caller reads the original's is wrong (it was a limit of the verdict).
    // 66: registers saved below a function's variables are no arguments of an import, and what is popped directly after a call is its caller's to remove.
    // 67: ... nor are those a function saves whose beginning is not known, where its caller removes the rest a few instructions later (MMSYS 7C481080).
    // 68: _ftol, _CIpow and the others with their numbers on the coprocessor's stack take nothing off the other (TWAIN_32 7CBF4DD7).
    // 69: what is called in place of a function found different keeps every register its declaration says holds an argument, EAX and EDX alone too
    // (KERNEL32's bff7427b takes one in EDX: it was given the value of no meaning).
    // 70: an input that leads the original into one of its writable data sections is no observation (KERNEL32's thunks have code in .data, where a run finds
    // zeros or landing pads: both builds ran those as instructions).
    // 71: GetStartupInfo fills its structure, and a structure of more than eight dwords is filled whole (D3DXOF 7ECB6990 read what its stack held).
    // 72: a function whose original never came to its end on any input, by a return or a call that never comes back, is not judged: two builds that fault
    // alike, or are cut off alike, show nothing.
    // 73: no input changes a word of a code section that cannot be written (KERNEL32's thunks call through a pointer in .text: inputs that put a landing pad
    // there made them look proven).
    // 74: a function that uses a name nothing has (`option undefsok`) is not run into nothing: it does not compile, "links without NAME", and the original's
    // takes its place for those that call it.
    // 75: what the original's file has in sections that cannot be written (.rdata: tables, texts, doubles) is in memory for both sides, and no input changes
    // it. Both read zeros there, or values made up for them. An argument that the original reads from a local it has not written since it was entered is no
    // difference (COMCTL32's BFEFD295 gives BitBlt the place of a RECT that nobody filled).
    // 76: a flat thunk takes as many arguments as the function it ends in says (KERNEL32's FT_Exit20: 20 bytes), not as the next `ret` behind it, which is
    // another function's. Where the original is cut off at the step limit and the rebuild ended, the original gets the rebuild's larger limit too, and its
    // own end is what counts. An input on which the original ends or calls otherwise with something else left on the stack, no later than the
    // rebuild does, is left out (it was where calls were answered, only), and their number is among the limits.
    // What the original does otherwise itself is excused and nothing beside it. What a function wrote into a record or text of its own frame is compared
    // where it hands the address to a call (win32_records.cpp). Of what the original reads, one argument, one byte of memory or one answer of an import at a
    // time is tried with its sign turned.
    // 77: a C function called through a pointer is recorded with the arguments its caller takes off behind it. wsprintfA and the C library's own leave theirs,
    // wherever that is. Callbacks are counted after the rebuild had its larger limit, and an input on which the original reads its frame's address at 0
    // (fs:[0], taken for a field) is left out.
    // 78: an address of the stack is one wherever a run gives it: as the result (COMCTL32's BFED6C4D), and with the number every import answers added to it, the
    // end of a text in a local (`lstrcpyA(text + LoadStringA(..., text, ...), ...)`, SHLWAPI's StrFromTimeIntervalA).
    // A function that gives EAX back as it was called with, whose callers go on with it, has lost its result in C (KERNEL32's BFF7426D).
    // 81: an input that is a function's address by chance is the same number for the rebuild, and only where the two differ then its own function's (COMCTL32's
    // BFEFBB6D multiplies it); and what lay in a record already is nothing the rebuild put there (GDI32's BFF3AD45).
    // And the stack is empty when a run begins, whatever ran before (GDI32's BFF388A1).
    static constexpr int kRev = 81;
    static constexpr std::size_t kArity = 8;                        // the arguments every function is given
    static constexpr std::size_t kVaried = 4;                       // of them, those given each constant the function tests in turn (the rest: path by path)
    static constexpr std::size_t kMaxCalls = 64;                    // calls into imports a fingerprint records
    static constexpr std::size_t kMaxDirected = 16;                 // directed inputs kept per body
    static constexpr std::size_t kHarvestDepth = 2;                 // how far into callees to look for what branches test
    static constexpr std::size_t kHarvestFunctions = 12;
    static constexpr std::size_t kMaxReach = 6000;                  // addresses of reached instructions a fingerprint keeps
    static constexpr std::uint32_t kFillMax = 0x40000;              // bytes of a data section given values of its own
    static constexpr std::int64_t kMaxSupport = 1500;               // out-of-batch callee bodies pulled in per batch (the profile says it)
    // The rebuild is given this many steps when it stopped at the limit where the original returned.
    static constexpr std::int64_t kRoom = 25 * emulate::emulator::kMaxInsns;

    // A region of pointers that all resolve to a safe RET, so a pointer or handle argument that is dereferenced OR called through lands on
    // a clean return instead of a null fault. Both live inside the tracer's scratch window (0x200000..0x210000).
    static constexpr std::uint32_t kObject = 0x206000, kSafe = 0x207800;
    static constexpr std::uint32_t kBefore = 0x100;   // bytes of the first object before the address a function is given
    // The blocks imports give out: in the scratch window too, past the landing pads.
    static constexpr std::uint32_t kBlocks = 0x209000, kBlock = 0x1000;
    static constexpr std::int64_t kBlockCount = 7;
    // Does the import return memory it gives out ("GlobalAlloc", in any case)?
    static bool gives_memory(std::string_view import);
    // The structure the import fills through its argument of that number ("USER32.GetClientRect", 1: 4 dwords), 0 dwords for none.
    static emulate::native_trace::Options::Filled fills(std::string_view import, std::int64_t argument);
    // The oracle's stack (and the RET landing pad just under it): writes there are the function's own frame, laid out differently by every
    // compiler.
    static constexpr std::uint32_t kStackLow = emulate::emulator::kStackBase;
    static constexpr std::uint32_t kStackHigh = emulate::emulator::kStackBase + emulate::emulator::kStackSize;

    // ---- the inputs --------------------------------------------------------------------------------------------------------

    // An input: the stack arguments and what imported calls return (compare::Input), memory it sets before the run, and what only this lane
    // adds: the first (two) arguments in ECX (and EDX), the arguments as the calls name them, a larger step limit for a rebuild stopped at
    // the limit, and the registers EBX ESI EDI EBP held at entry.
    // What a function returns, by its declaration: a 32-bit value (EAX), a 64-bit one (EDX:EAX) or a floating-point one (ST0).
    // Nothing: its C gives no value (`return;`). What the original leaves in EAX then says nothing about the C, and kLeaves is among the verdict's limits:
    // whoever puts that C in place of the original looks whether a caller reads it. Lost: the same, where a caller in the module itself is known to
    // read it: its C is wrong.
    enum class Result : std::uint8_t { Word, Pair, Float, Nothing, Lost };
    static constexpr std::string_view kLeaves = "leaves-a-value";
    static constexpr std::string_view kLeftOut = "reads what nothing gave";       // (an input's: why a run is no observation)
    static constexpr std::string_view kNoEnd = "the original did not end";        // (another one: neither with all the room there is)
    static constexpr std::string_view kLeftOutInputs = "leftover-inputs";         // ("leftover-inputs=2": how many inputs that left out)
    static constexpr std::string_view kNoHandler = "handler-not-run";   // it has a `__try`, and no run came to what is behind its `__except`
    // The Result of a declaration such as "uint8 __stdcall f(uint4 a);" (a pointer, or a type not known, is a Word).
    static Result result_of(std::string_view declaration);
    // Whether a function's C gives no value: it has a `return;` or none at all.
    static bool gives_nothing(std::string_view text);

    // Which of the registers a call may change (EAX, ECX, EDX) hold arguments of a function, by what its C is compiled with: the header's
    // `#pragma aux name ... parm [..]`, or a declaration as __fastcall. A function neither says it of has all its arguments on the stack.
    enum Given : std::uint32_t { kInEax = 1, kInEcx = 2, kInEdx = 4 };
    static std::uint32_t registers_given(std::string_view header, std::string_view declaration, std::string_view name);

    struct Vector : compare::Input {
        std::optional<std::vector<guided::MemInit>> mem_init;
        std::optional<std::uint32_t> ecx, edx;
        std::uint32_t eax = 0;                               // (what the caller left there: undefined_ret_bits)
        std::optional<std::vector<std::int64_t>> given;      // before ecx / edx took some
        std::optional<std::int64_t> room;
        std::optional<std::map<std::int64_t, std::uint32_t>> given_back;   // calls give kSafe back through pointers to locals, or these (native_trace::GivenBack's places)
        bool memory = false;                     // imports that give out memory do (kBlocks), whatever the others return
        std::optional<std::array<std::uint32_t, 4>> sentinels;
        std::optional<std::vector<std::pair<std::string, std::int64_t>>> pads;   // a rebuild's run: the landing pads the original called, in order, with the arguments each took
        Result result = Result::Word;            // which registers the run's result is read from
        bool marked = false;                     // a called function's locals hold a mark until it writes them (emulator::TraceOptions::mark_leftovers)
        bool own_functions = false;              // a rebuild's run: an input that is one of the original's functions is the rebuilt one (win32::with_functions_of_the_rebuild)
        bool places = false;                     // the memory the run left changed is given place by place, "address=byte ...", not as a digest
    };
    // How the arguments are given to a function: the identity, or the first one or two in ECX and EDX.
    using Shape = std::function<Vector(const Vector&)>;

    static Vector in_ecx(const Vector& v);       // a member function's object in ECX, the rest on the stack
    static Vector in_ecx_edx(const Vector& v);   // the first two in ECX and EDX

    // The fixed inputs: zeros; scratch pointers; provisioned objects whose every field is a landing pad; counting numbers.
    static std::vector<Vector> vectors();
    // More inputs, run only for a body that already matched on every fixed one: imports that succeed, objects whose fields are not
    // pointers, boundary integers, reversed orderings, mixes of pointers and integers.
    static std::vector<Vector> confirm_vectors();
    // A pretend object whose every field is a pointer to a landing pad of its own: a call through a field returns, and WHICH field was
    // called through is seen.
    static std::vector<guided::MemInit> provisioned_memory();
    // The landing pads: each word is its own address, so whatever is reached through one, however deep (object, table, method), is a pad again.
    static guided::MemInit landing_pads();

    static guided::Input to_guided(const Vector& v);
    static Vector from_guided(const guided::Input& v);

    // Input `v` (as the run is given it: shaped) with the named inputs (the shadow's variables) set to `values`: an argument dword, ECX or
    // EDX, what the answered imports return, bytes of memory (put after the input's own, so they are what the run finds there). Nothing
    // when no value differs.
    static std::optional<Vector> derive(const Vector& v, const concolic::Values& values, const concolic::Vars& names, const Shape& shape);

    // The bits of the original's return value that are not a result at all: a function returning 16 or 8 bits leaves the rest of EAX as it
    // was, often a copy of a register the caller owns. 0, 0xFFFF0000, 0xFFFFFF00 or 0xFFFFFFFF.
    using RunOriginal = std::function<compare::Fingerprint(const Vector&)>;
    static std::uint32_t undefined_ret_bits(const RunOriginal& original, const Vector& v, const compare::Fingerprint& a);
    // The input with other values in the saved registers and on the stack nothing has written.
    static Vector with_leftovers(const Vector& v, std::uint8_t byte = 0xA5);
    // The dwords of arguments a flat thunk takes off, from its own code followed to its end: its `ret`, or the FT_Exit function it jumps to. Nothing when it
    // ends elsewhere.
    static std::optional<std::int64_t> thunk_arguments(const formats::pe_functions::PeCarve& module, const platforms::Decoder& decoder, std::uint32_t va);
    // Whether the original itself (whose run on `v` was `a`) comes out different where the rebuild's run `b` does (`d`: in what), when the saved registers and
    // the stack it has not written hold something else: what it does on `v` from there on is then no more a rebuild's business than its own. Only what the
    // original does otherwise itself is excused:
    //   a call or an end   the original parts from itself at an earlier call, or at the same one. There a call it makes both times has to be the rebuild's too,
    //                      with no other argument changed than those the original gives otherwise.
    //   the result         the bytes of it that are not the same in the original's two runs.
    //   memory             the places (`rebuilt` runs the rebuild again to name them; without it, none is excused).
    //   the stack's move and the saved registers, each by itself.
    static bool follows_leftovers(const RunOriginal& original, const Vector& v, const compare::Fingerprint& a, const compare::Fingerprint& b, compare::Difference d,
                                  const RunOriginal& rebuilt = {});
    // The rebuild's run `b` where it ended and the original (whose run on `v` was `a`) was cut off at the limit. The original is given what a rebuild gets in
    // that case, kRoom: where it then comes to the same end, `b` is as `a`; where it comes to another or to none, `b` is one that ended early, or no
    // observation (kLeftOut) when the original does otherwise with something else left on the stack. None either (kNoEnd) where the original did not end and
    // the rebuild ran past the usual limit and made all the calls the original had made by then: it may be the quicker of two long loops. Nothing where this says nothing about `b`.
    // Where the rebuild called into nothing and the original, run on, is no observation for the same reason, `b` is none either.
    // `no_result`: bits of the return value the C does not give. `further`: what was different then, in words.
    static std::optional<compare::Fingerprint> ended_past_the_limit(const RunOriginal& original, const Vector& v, const compare::Fingerprint& a, const compare::Fingerprint& b,
                                                                    std::uint32_t no_result = 0, const RunOriginal& rebuilt = {}, std::string* further = nullptr);
    // The rebuild's run `b` with the original's own arguments in the calls where the original (whose run on `v` was `a`) hands on a local of its own that it
    // has not written since it was entered: what an earlier call left there is laid out by each compiler in its own way. Nothing when the calls differ in
    // anything else -- also in an argument the original did write, or worked out from such a local.
    static std::optional<compare::Fingerprint> without_leftover_arguments(const RunOriginal& original, const Vector& v, const compare::Fingerprint& a, const compare::Fingerprint& b);

    // The import-call part of a fingerprint's name for an import: upper case, the module's extension dropped, one separator, so that the two
    // builds' import-table spellings of the same import compare equal ("KERNEL32.dll!#21" and "KERNEL32!#21").
    static std::string normalise_import(std::string_view name);
    // What the function `api` (as normalise_import writes it) takes of its argument number `index`: of a parameter that is a byte or a word its low bits.
    // The rest is whatever the register held that was pushed.
    static std::int64_t taken(std::string_view api, std::size_t index, std::int64_t argument);
    // Toolchain and thunk imports that differ by code generation (ours against Microsoft's), not by the body's logic: left out of the
    // fingerprint.
    static bool is_noise(std::string_view api);

    // Whether an import never comes back to its caller (its name as normalise_import writes it): a run that made such a call last ended there.
    static bool never_returns(std::string_view api);

    // ---- one function ------------------------------------------------------------------------------------------------------

    // One function to judge.
    struct Item {
        std::string key;                         // its address as the store's keys write it
        std::uint32_t va = 0;
        std::filesystem::path dll;               // the rebuilt DLL
        std::uint64_t entry = 0;                 // where the function is in it
        int regs = 0;                            // 2: first two arguments in ECX and EDX, 1: the first in ECX, else 0
        std::uint32_t given = 0;                 // which of EAX, ECX and EDX hold arguments (Given)
        Result result = Result::Word;             // what the function returns, by its declaration
    };

    // How the lane finds what it asks of the world (everything but the build's own files and the decompiler's).
    struct Services {
        // What makes a build; a program that only judges has neither.
        // The module's functions decompiled and made compilable, in `work`.
        std::function<decompile::c_text::Compilable32(const std::filesystem::path& module, const std::vector<decompile::c_text::Va>& functions,
                                                      const std::filesystem::path& work)>
            compilable = {};
        // The functions in `order` compiled and linked into one DLL.
        std::function<build::functions::Built32(const std::filesystem::path& module, const decompile::c_text::Compilable32& made,
                                                const std::vector<std::string>& order, const std::filesystem::path& work)>
            build_dll = {};
        build::functions::Tools32 tools = {};                        // (part of the profile)
        // How the emulator finds modules by name and path (the corpus's retail copies), and the headers' declarations.
        emulate::emulator::Environment tracer = {};
        // How many arguments (dwords) an import takes: the headers' answer, else the knowledge base's table; nullopt when not known.
        std::function<std::optional<std::int64_t>(std::string_view dll, std::string_view name)> import_argc = {};
        // The starts of the functions the thunk compiler generated in a flat-thunk module: not C, not rebuilt, and entered as imports.
        std::function<std::vector<std::uint64_t>(const std::filesystem::path& module)> flat_thunk_stubs = {};
        // The functions of a module that hand their call on to code outside it, which takes off the arguments of each call.
        std::function<std::vector<std::uint64_t>(const std::filesystem::path& module)> hand_on = {};
        // The calls through a pointer of a module's code, by the call's address: the dwords the callee takes off (-1-n where the caller takes off n). Those
        // nothing says it of are left out.
        std::function<std::map<std::uint64_t, std::int64_t>(const std::filesystem::path& module)> pointer_calls = {};
        // The functions of a module whose result a caller in it reads.
        std::function<std::vector<std::uint64_t>(const std::filesystem::path& module)> results_read = {};
        emulate::pcode::LifterSet* lifters = nullptr;                // none: inputs are guessed, not found path by path
        lane_common::FingerprintStore fingerprints = {};             // unset: nothing is kept
        std::function<std::optional<std::string>(const std::filesystem::path&)> content_sha = {};   // the corpus's SHA-256
    };

    // What judging a function needs of the whole build: shared by every function of it, and safe to use from several threads.
    class Context;

    explicit Win32Lane(Services services);
    ~Win32Lane() override;

    const std::string& name() const override;
    // The digest covers the revision, the comparer's, the compiler's options, the fixed inputs and the exploration's limits.
    Profile profile(const std::filesystem::path& module_path) const override;
    // The module's functions (the carve's starts), decompiled and made compilable. A preparation carries its Compilable32 to build().
    std::unique_ptr<Prepared> prepare(const std::filesystem::path& module_path, const std::filesystem::path& work) const override;
    // Compile the functions with an address, link one DLL, and place it beside the original. The functions the compiler rejected, and
    // those the link did not place, are `missing`; a flat thunk's stubs are left to the original.
    Built build(const Prepared& prepared, const std::filesystem::path& module_path, const std::filesystem::path& work) const override;

    Built reopen(const std::string& handed, const std::filesystem::path& module_path) const override;
    std::optional<Built> with_originals(const Built& built, const std::set<std::string>& names, const std::filesystem::path& module_path) const override;

    struct PreparedModule final : Prepared {
        decompile::c_text::Compilable32 module;
        std::map<std::string, std::int64_t> va;      // name -> address (the inverse of by_va)
        void set_text(const std::string& name, std::string text) override {
            module.texts[name] = text;                // (the build reads the module's)
            texts[name] = std::move(text);
        }
    };

    // The addresses of the module's functions, ascending (the carve's).
    static std::vector<std::uint32_t> functions(const std::filesystem::path& module_path);

    // What the reconstruction path is told: a verdict is per function.
    static reconstruct::KindTraits traits();

    // The verdict of one function. Safe to call from several threads at once.
    static store::Judgement judge_function(const Context& context, const Item& item);

    // What `Built::handed` says: the functions, their names in the build's order, and what the context is told.
    static void place_originals(Context& context, const std::map<std::string, Item>& items);   // fills Context::original_of
    static std::map<std::string, Item> read_handed(const std::string& handed, Context& context, std::vector<std::string>& order);

private:
    Services services_;
};

}  // namespace cb::verify::lanes
