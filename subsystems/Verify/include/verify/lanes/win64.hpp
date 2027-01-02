// verify/lanes/win64.hpp -- what is particular to reconstructing an x64 Windows module.
//
// The module is decompiled and made compilable (decompile/c_text_x64: the runtime library's functions named and left to the
// original), every function is compiled with Visual C++'s x64 compiler and one DLL linked (build/functions), and each function
// is run beside the original in Unicorn's x64.
//
// Both sides run in one memory: the original image at its own base, the rebuilt DLL above it. What the rebuilt C reaches that it
// does not have itself -- a global, an import, a function of the runtime library -- is the original's at the original's address,
// so both sides read and write the same globals and call the same imports. Every import slot of the original holds a landing
// address of its own; a call that lands there is recorded (its name and as many arguments as the Windows SDK declares it with)
// and answered with the input's stand-in result.
//
// A module that is not Windows' own may have functions of the System V convention (pe_x64_arguments::Convention): each is called, and its result and saved
// registers compared, as its own says; the rebuilt ones are compiled by clang, which has both.
//
// The Windows x64 convention: the first four arguments in RCX, RDX, R8 and R9, the rest on the stack above 32 bytes the caller
// keeps for them. Compared: how the run ends, the result in RAX (not for a function that returns nothing), the import calls in
// order, the module's writable data and the memory behind pointer arguments as the run left them, how far the stack moved, and
// whether RBX, RBP, RSI, RDI and R12-R15 were handed back. A pointer into the stack is compared as "stack": the two frames are
// laid out differently; the address of a rebuilt function (a callback handed to an import) as the original function's.
//
// What the lane needs of its surroundings is given to it (`Services`): the decompiler's services, the function builder and the
// x64 tools, how many arguments an import takes, and where fingerprints are kept. A `Kind` (kind.hpp).
#pragma once

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <span>
#include <string_view>
#include <string>
#include <vector>

#include "build/functions.hpp"
#include "decompile/c_text.hpp"
#include "formats/pe_x64_arguments.hpp"
#include "verify/compare.hpp"
#include "verify/guided.hpp"
#include "verify/lane_common.hpp"
#include "verify/lanes/kind.hpp"
#include "verify/reconstruct.hpp"

namespace cb::verify::lanes {

class Win64Lane final : public Kind {
public:
    struct Context;   // (below)
    // Bump when what a verdict depends on changes.
    // 2: a fault is one ending, whichever access faulted. 3: calls to short addresses, undeclared calls refused. 5: inputs aimed at the
    // constants the code compares with; scratch memory of pointers. 6: one function at a time. 7: guided inputs (comparisons turned,
    // switch cases, pointers put where a run faulted), zeroed scratch memory. 8: the thread's and the process's environment blocks
    // (GS) and the shared user data, a system call answered and recorded (its number and arguments), an import that returns a
    // pointer given one into the scratch memory. 9: memory is there wherever the code reaches, a call to where no code is is answered,
    // runs with every callee answered (Vector::alone), an address in the frame is the same on both sides, a refused callee is the original's.
    // No run ends by the clock.
    static constexpr int kRev = 37;
    static constexpr std::size_t kArguments = 6;                              // RCX, RDX, R8, R9 and two on the stack
    static constexpr std::uint64_t kStackBase = 0x10000000, kStackSize = 0x400000;
    static constexpr std::uint64_t kScratchBase = 0x20000000, kScratchSize = 0x10000;   // where pointer arguments are aimed
    static constexpr std::uint64_t kLandingBase = 0x7FF000000000;             // one 16-byte landing per import slot
    static constexpr std::uint64_t kReturnAddress = 0x7FFE00000000;           // the run ends when it gets here
    static constexpr std::uint64_t kMaxSteps = 200000;                        // instructions a run may take
    static constexpr std::uint64_t kMoreSteps = 16 * kMaxSteps;               // ... and the few that were cut off in code no other run got through
    static constexpr int kMostLonger = 4;                                     // how many those are
    static constexpr std::uint64_t kRebuiltGap = 0x10000000;                  // the rebuilt DLL sits at least this far above the original

    static constexpr std::size_t kMostArguments = 16;                         // an input sets at most this many (the rest of the stack is zeros)
    static constexpr std::uint64_t kAnswerBase = kScratchBase + 0x7000;       // what an import that returns a pointer gives
    // The thread's environment block (GS's base: itself at 0x30, the process's block at 0x60), the process's, and the page of data the
    // kernel shares with every process (KUSER_SHARED_DATA, whose byte at 0x308 says how a system call is made: 0, `syscall`).
    static constexpr std::uint64_t kTebBase = 0x30000000, kTebSize = 0x2000;
    static constexpr std::uint64_t kThreadBase = 0x38000000;                  // Unix's: what FS is based on, whose first word is its own address (its variables are below)
    static constexpr std::uint64_t kPebBase = kTebBase + kTebSize, kPebSize = 0x1000;
    static constexpr std::uint64_t kSharedUserData = 0x7FFE0000, kSharedUserDataSize = 0x1000;
    static constexpr std::uint64_t kProcessId = 0x1A4, kThreadId = 0x1A8;

    // An input: the arguments and what imports return (compare::Input), what the scratch memory holds, and bytes written over it.
    //   Counting   bytes counting up, so a pointer argument reads something other than zeros
    //   Pointers   every 8-byte word the address of another place in it -- so code that follows a pointer it read can go on
    //   Zeros      zeros: a structure's pointers are null, its counts nothing
    // `mem` is written after the fill, block by block: into the scratch memory or the original image's writable sections (its
    // globals), or where nothing is mapped; a block over its code or constants is left out.
    // (Lists: a pointer, a small count, a pointer ... as lists and strings are held, in either order)
    enum class Fill : std::uint8_t { Counting, Pointers, Zeros, Lists, CountedLists };
    struct Vector : compare::Input {
        Fill fill = Fill::Counting;
        std::vector<guided::MemInit> mem;
        // The function by itself: a call of another function of the module that makes calls of its own is recorded, with the arguments
        // that function is known to read, and answered as an import is. So each argument it passes is compared, and the code after the call runs.
        bool alone = false;
        std::uint64_t lower = 0;                        // how much further down the stack starts than it does for every other input (differs_by_place_alone)
        std::uint64_t garbage = 0;                      // what is in place of nothing in every register no function is given anything in, and in the stack below it (less_its_garbage)
        std::map<std::string, std::uint64_t> replies;   // what single calls answer, by their turn ("0", "1" ...): `stub_ret` is for the others
    };
    // The inputs every function is run on: small numbers, edge values, and pointers into the scratch memory (whose bytes count up).
    static std::vector<Vector> vectors();
    // Inputs aimed at what the function's own code tests: the constants it compares values with (`cmp`, `sub`, `test` with an
    // immediate in `code`, its bytes at `va`), each given in every argument and as what imports return, and beside pointers. At most
    // `most`.
    static std::vector<Vector> directed(ByteView code, std::uint64_t va, std::size_t most = 6);

    // The search as guided (verify/guided) sees an input: eight-byte little-endian words; the fill rides along as an extra.
    static guided::Input to_guided(const Vector& v);
    static Vector from_guided(const guided::Input& g);

    // A condition code (the part after j, set or cmov: "e", "nbe", "rcxz" ...) as RFLAGS (and RCX) make it; nullopt for one that
    // is not a condition.
    static std::optional<bool> condition(std::string_view cc, std::uint64_t rflags, std::uint64_t rcx);

    // One operand of an instruction as Capstone writes it (Intel syntax): a register ("r8d"), an immediate ("0x2a", "-5"), or memory
    // ("dword ptr [rcx + rdx*4 + 0x10]", "byte ptr [rip + 0x1f3e]"). `size` in bytes (0: not said). nullopt for what this does not
    // read (a segment-relative address, a vector register).
    struct Operand {
        enum class Kind : std::uint8_t { Reg, Imm, Mem } kind = Kind::Imm;
        unsigned size = 0;
        std::string reg;                  // Reg: the register, upper case ("R8D")
        std::uint64_t imm = 0;            // Imm: its value; Mem: the displacement
        std::string base, index;          // Mem: the registers (upper case; "RIP" for rip-relative), "" for none
        unsigned scale = 1;
    };
    static std::optional<Operand> operand(std::string_view text);
    static std::vector<std::optional<Operand>> operands(std::string_view op_str);

    // What the guided search needs of one run of the original: its conditional jumps (and setcc/cmovcc, as decisions) in the
    // function's own code [span), each with what was compared just before it, every instruction of it that ran, and what each call was answered.
    struct Trace {
        guided::Observation observation;
        bool faulted = false;
    };
    static std::optional<Trace> trace(const Context& context, std::uint64_t entry, std::pair<std::uint64_t, std::uint64_t> span, const Vector& v);

    // Inputs for the function at [span) beyond `seeds`: branch-guided inputs (each
    // comparison before a jump turned the other way), and each case of a switch (a bound compared before an indirect jump). Each
    // takes a direction, or runs an instruction, that no input before it did. None when CB_NO_GUIDED is set.
    static std::vector<Vector> guided_inputs(const Context& context, std::pair<std::uint64_t, std::uint64_t> span, std::span<const Vector> seeds);

    // An image in memory: its extent, its sections' bytes, which of them the code writes, and its import slots.
    struct Image {
        std::uint64_t base = 0, end = 0;
        struct Region {
            std::uint64_t va = 0;
            Bytes bytes;
            bool writable = false;
        };
        std::vector<Region> regions;
        std::map<std::uint64_t, std::string> slots;   // import slot -> the import's name
        // The whole of it laid out as it is loaded, each import slot holding its landing (made by finish()): every run reads this one copy, but for
        // the pages something writes.
        std::shared_ptr<const Bytes> laid_out;         // from the first page boundary in it
        std::set<std::uint64_t> own_pages;             // the pages each run has a copy of: those of the writable sections
    };
    // An x64 PE as the lane runs it (FormatError for a file that is not one).
    static Image read_image(const std::filesystem::path& path);

    // A function of the original that is answered in place of being run (Vector::alone).
    struct Callee {
        std::uint64_t va = 0;
        formats::pe_x64_arguments::Arguments reads;
    };
    // What judging a function needs of the whole build.
    struct Context {
        Image original;
        std::optional<Image> rebuilt;
        std::map<std::string, int> argc;               // {import: the arguments the Windows SDK declares it with}
        std::set<std::string> pointer_results;         // the imports the Windows SDK declares to return a pointer (or a handle)
        // {system call number: the arguments the SDK declares its stub with} for the module's own stubs (ntdll's NtClose: 0xf, 1)
        std::map<std::uint32_t, int> syscall_argc;
        std::set<std::uint32_t> declared_syscalls;   // ... those a declaration gives; finish() adds the others, as their stubs' calls give them
        // {where a rebuilt function starts: where the original's does}: judging one function, every other rebuilt one is a jump to the
        // original's, so the verdict is on the function's own C (a wrong callee does not sink its callers)
        std::map<std::uint64_t, std::uint64_t> originals;
        std::map<std::uint64_t, formats::pe_x64_arguments::Arguments> arguments;   // what each function of the original is seen to read of its caller's
        // ... and of these only so many bytes, as the C of that function says (its own verdict is on that): {the function: {which integer argument: bytes}}.
        // `mov ebx, esi` hands on a `char` with whatever its caller left above it.
        std::map<std::uint64_t, std::map<std::size_t, std::uint8_t>> narrow;
        std::map<std::uint64_t, std::set<std::uint64_t>> tables;                  // where each switch of the original goes on to, by its jump
        // ---- made by finish() of the above
        Image running;                                 // the original with such a jump only where a function that never returns starts: a run ends there
        Image alone;                                   // the original with a jump to its landing where each of `callees` starts
        std::optional<Image> rebuilt_calls;            // the rebuilt DLL with a jump to the original's where each function starts
        std::vector<Callee> callees;                   // in the order of their landings, from `callee_base`
        std::uint64_t callee_base = 0;
        std::set<std::uint64_t> syscall_stubs;         // the original's functions that are a system call and nothing else
        std::optional<std::string> sha;                // the original's content hash: what its fingerprints are filed under
        std::string facts;                            // ... and a hash of what the judge knows of its functions (set by finish): that decides what a run records
        lane_common::FingerprintStore fingerprints;
        std::chrono::microseconds at_most = std::chrono::minutes(2);   // a run that the clock stops has no result (lane_common::OutOfTime)
    };
    // Make ready what the runs share, once the rest is there. `starts`: the original's functions.
    static void finish(Context& context, std::span<const std::uint64_t> starts);
    // What of RAX a function gives back: nothing (the decompiler found it `void`), the low half (`int f()`: the rest is whatever was there), or all;
    // or a floating-point number, which is in XMM0.
    static constexpr int kNoResult = 1, kLowFourBytes = 4, kFloatFour = 5, kFloatEight = 6;
    // One function to judge.
    struct Item {
        std::string key;
        std::uint64_t va = 0, end = 0;                 // [its start, the next function's start)
        std::uint64_t rebuilt_va = 0;
        int result_kind = 0;                           // kNoResult, kLowFourBytes, kFloatFour, kFloatEight, or 0: RAX whole
    };

    // What a run left and where it faulted, kept for `difference_told`.
    struct Traced {
        Bytes left;             // the memory compared, in the order fingerprint() reads it
        std::map<std::uint64_t, std::uint64_t> elsewhere;   // the words changed where nothing was mapped
        std::string fault;      // the emulator's words and the registers there; empty for a run that did not fault
        std::string saved;      // the saved registers not handed back
        std::uint64_t low = 0, high = 0;   // a result of two words, each
    };
    // What one run of `entry` did on input `v`: with the rebuilt DLL in memory too (`rebuilt`: every rebuilt function but `entry`
    // jumping to the original's), and the original's own instructions counted (`own`, for the original's side).
    static compare::Fingerprint fingerprint(const Context& context, std::uint64_t entry, const Vector& v, bool rebuilt, int result_kind,
                                            std::optional<std::pair<std::uint64_t, std::uint64_t>> own = std::nullopt, Traced* traced = nullptr,
                                            std::uint64_t most_steps = kMaxSteps);
    // The integer parameters a function's C declares narrower than eight bytes: {which one: its bytes}. In the System V convention the
    // floating-point ones are written first and counted for themselves.
    static std::map<std::size_t, std::uint8_t> narrow_parameters(std::string_view text, bool system_v);
    // Whether all that differs in what the two sides left is what depends on where the stack is: a number made of an address in it (an allocator's seed),
    // which both sides leave another of when their stack starts elsewhere. How deep a function's own frame is, is its compiler's affair.
    static bool differs_by_place_alone(const Context& context, const Item& item, const Vector& v);
    // `made` (the rebuilt function's on `v`) with the arguments of its calls and the result that depend on where the stack is, on both sides, as `first` (the
    // original's) has them: what was read through an index nobody gave it, an entry of an array in its frame a gigabyte away, is another thing for every frame.
    static compare::Fingerprint less_its_place(const Context& context, const Item& item, const Vector& v, const compare::Fingerprint& first, compare::Fingerprint made);
    // `made`, a run of the rebuilt function that differs from the original's `first`, with what differs by garbage alone taken as the original's: a value the
    // original never set (what its caller's registers or the unused stack happened to hold) is another one when they hold something else, and no source says
    // which. Where such a value decides what the original does, the input says nothing, and counts as one cut off.
    static compare::Fingerprint less_its_garbage(const Context& context, const Item& item, const Vector& v, const compare::Fingerprint& first, compare::Fingerprint made);
    // What the two sides did on `v`, for a person: how each ended and where it faulted, the registers it did not hand back, its first
    // calls, and where the memory it left differs (CB_WIN64_TRACE prints it for every function that differs).
    static std::string difference_told(const Context& context, const Item& item, const Vector& v);
    // The verdict of one function. Safe to call from several threads at once.
    static store::Judgement judge_function(const Context& context, const Item& item);

    struct Services {
        // What makes a build; a program that only judges has neither.
        // The module decompiled and made compilable, in `work`.
        std::function<decompile::c_text::ModuleX64(const std::filesystem::path& module, const std::filesystem::path& work)> compilable = {};
        // The functions in `order` compiled and linked into one image at `base`.
        std::function<build::functions::BuiltPowerPc(const decompile::c_text::ModuleX64& made, const std::vector<std::string>& order,
                                                     const std::filesystem::path& work, std::uint64_t base)>
            build_dll = {};
        std::function<std::optional<int>(std::string_view import)> import_argc = {};   // none: an import's call is compared by its name
        lane_common::FingerprintStore fingerprints = {};
        std::function<std::optional<std::string>(const std::filesystem::path&)> content_sha = {};
        std::function<std::optional<std::string>(std::string_view import)> import_returns = {};   // the type an import returns, as the SDK says
        bool clang = false;   // the rebuilt functions are clang's (X64Tools::clang): a verdict is that compiler's, kept under a profile of its own
    };
    // A type the Windows SDK returns that is a pointer or a handle (`LPVOID`, `HANDLE`, `HMODULE`, `PVOID`, `char *`).
    static bool is_pointer_type(std::string_view type);
    // What an import gives back on input `v` (its `stub_ret`): a pointer into the scratch memory for one that returns a pointer,
    // unless the input says null or gives a pointer itself.
    static std::uint64_t answer(const Context& context, const std::string& import, const Vector& v);

    // Visual C++'s x64 compiler and linker on this computer: the newest Hostx64/x64 of a Visual Studio under `roots` (default: the
    // standard places, and with no Visual Studio there, clang and lld-link of the PATH); nullopt when none is installed.
    static std::optional<build::functions::X64Tools> find_tools(const std::vector<std::filesystem::path>& roots = {});
    // clang and lld-link, for a module with functions of the System V convention, which Visual C++ cannot make: `tools` itself where it is clang, else the one
    // beside it in its Visual Studio, else the PATH's.
    static std::optional<build::functions::X64Tools> find_clang(const build::functions::X64Tools& tools);
    // The tools in a folder the settings name: cl.exe and link.exe, else clang and lld-link.
    static std::optional<build::functions::X64Tools> tools_in(const std::filesystem::path& folder);

    explicit Win64Lane(Services services) : services_(std::move(services)) {}

    const std::string& name() const override;
    Profile profile(const std::filesystem::path& module_path) const override;
    std::unique_ptr<Prepared> prepare(const std::filesystem::path& module_path, const std::filesystem::path& work) const override;
    Built build(const Prepared& prepared, const std::filesystem::path& module_path, const std::filesystem::path& work) const override;
    Built reopen(const std::string& handed, const std::filesystem::path& module_path) const override;

    struct PreparedX64 final : Prepared {
        decompile::c_text::ModuleX64 module;
        void set_text(const std::string& name, std::string text) override {
            module.made.set_text(name, text);
            texts[name] = std::move(text);
        }
    };

    static reconstruct::KindTraits traits();

private:
    // How much further down the stack starts when what depends on its place is looked for (multiples of sixteen, as every frame is).
    static constexpr std::uint64_t kPlaces[] = {0x1A70, 0x0930, 0x2C50};
    static bool differs_by_place(const Context& context, const Item& item, const Vector& v, std::uint64_t place);
    Services services_;
};

}  // namespace cb::verify::lanes
