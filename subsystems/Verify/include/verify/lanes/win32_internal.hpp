// verify/lanes/win32_internal.hpp -- what the modules of the 32-bit judge lane share and nobody else needs: the context of a build
// (the emulators a judge runs on, the stubs, the caches) and the runs and searches a judge is made of.
#pragma once

#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "platforms/decoder.hpp"
#include "verify/lanes/win32.hpp"

namespace cb::verify::lanes {

// One Tracer is for one thread's sequence of runs: judges on several threads each take one from the pool, and put it back.
class Win32TracerPool {
public:
    explicit Win32TracerPool(emulate::emulator::Environment environment) : environment_(std::move(environment)) {}

    class Lease {
    public:
        Lease(Win32TracerPool& pool, std::unique_ptr<emulate::emulator::Tracer> tracer) : pool_(pool), tracer_(std::move(tracer)) {}
        Lease(const Lease&) = delete;
        Lease& operator=(const Lease&) = delete;
        ~Lease() { pool_.release(std::move(tracer_)); }
        emulate::emulator::Tracer& get() { return *tracer_; }

    private:
        Win32TracerPool& pool_;
        std::unique_ptr<emulate::emulator::Tracer> tracer_;
    };

    Lease acquire();

private:
    void release(std::unique_ptr<emulate::emulator::Tracer> tracer);

    emulate::emulator::Environment environment_;
    std::mutex lock_;
    std::vector<std::unique_ptr<emulate::emulator::Tracer>> idle_;
};

// The stubs a flat thunk's compiler generated: a call into one goes on into 16-bit code through a pointer only Windows fills in; the judge
// enters it as it enters an import, removing the arguments its `ret N` removes, so the functions that call the 16-bit side can be judged at
// all.
struct Win32Stubs {
    std::map<std::uint64_t, std::string> at;                          // address -> name
    std::map<std::string, std::optional<std::int64_t>> argc;          // name -> arguments its `ret N` removes (none: not a whole number)
};

// What a function that hands its call on is entered as (Services::hand_on): an import of this module's. (Not "THUNK": those calls are no part of what a
// function does, is_noise; these are, with their arguments.)
inline constexpr std::string_view kHandsOn = "GATE";

// What of the original program each function's runs can depend on: the code it leads to, and what every run is given of the program. Two programs in
// which a function has the same footprint run it alike -- as far as the runs stay inside it, which is asked of each (`holds`).
class Win32Footprints {
public:
    using ImportArgc = std::function<std::optional<std::int64_t>(std::string_view, std::string_view)>;
    // `surroundings`: what the runs are given of the program besides its code and imports, as text.
    Win32Footprints(std::shared_ptr<const emulate::emulator::LoadedModule> module, const std::string& surroundings, ImportArgc argc);

    struct Footprint {
        std::string digest;                                             // empty: none is known
        std::vector<std::pair<std::uint64_t, std::uint64_t>> places;    // [lo, hi), ascending, none touching the next
    };
    const Footprint& of(std::uint64_t func) const;                      // (stays where it is)
    // Whether a run used nothing of the program's code outside `footprint`: ran, read or wrote it.
    bool holds(const Footprint& footprint, const emulate::native_trace::TraceRecord& record) const;
    // The program's code, first to last.
    emulate::native_trace::AddressRange code() const { return {lo_, hi_}; }

private:
    struct Piece {
        std::string digest;                 // empty: not looked at yet
        std::vector<std::size_t> leads;     // the pieces its bytes hold the address of
    };
    std::size_t piece_of(std::uint64_t va) const;
    const Piece& piece(std::size_t index) const;

    std::shared_ptr<const emulate::emulator::LoadedModule> module_;
    ImportArgc argc_;
    std::string shape_;
    std::uint64_t lo_ = 0, hi_ = 0;
    std::vector<std::uint32_t> starts_;     // of the pieces, ascending
    mutable std::mutex lock_;
    mutable std::vector<Piece> pieces_;
    mutable std::map<std::uint64_t, Footprint> footprints_;
};

class Win32Lane::Context {
public:
    Context(const Win32Lane::Services& services, std::filesystem::path original);

    const std::filesystem::path original;
    std::optional<std::string> sha;                                   // the original's content hash: what its fingerprints are filed under
    Win32Stubs stubs;
    std::map<std::uint64_t, std::int64_t> pointer_calls;              // Services::pointer_calls of the original
    // Where each function of the build starts in the rebuilt DLL -> in the original: a function's address handed on or stored is the original's.
    std::map<std::uint64_t, std::uint32_t> original_of;
    std::map<std::uint32_t, std::uint32_t> rebuilt_of;                // the other way
    lane_common::FingerprintStore fingerprints;
    emulate::pcode::Lifter* lifter = nullptr;                         // the x86-32 lifter; none: the inputs are guessed
    std::function<std::optional<std::int64_t>(std::string_view, std::string_view)> import_argc;
    mutable Win32TracerPool tracers;

    // The address range of an image (a PE module as loaded); (0, 0) when it cannot be read.
    std::pair<std::uint64_t, std::uint64_t> image_span(const std::filesystem::path& module) const;
    // The module's writable data sections as loaded.
    std::vector<std::pair<std::uint64_t, std::uint64_t>> writable(const std::filesystem::path& module) const;
    // Whether an address is in one of the original's writable data sections: what a run finds there is this lane's, not the file's.
    bool in_data(std::uint64_t address) const;
    // Whether an address is in one of the original's sections that nothing can write to: a run finds the file's own bytes there, whatever its input says.
    bool is_fixed(std::uint64_t address) const;
    // A decoder of 32-bit x86 with the operands' detail.
    const platforms::Decoder& decoder() const;

    // What the original's code says of a function: the instructions reachable from its entry (0 when not resolved).
    std::int64_t insn_count(std::uint64_t func) const;
    // The immediates the function (and the functions it calls, a few levels down) compares or masks with, and the data addresses it reads:
    // what its branches test, so what an input has to contain to get past them.
    struct Harvest {
        std::vector<std::uint32_t> constants;
        std::vector<std::uint32_t> globals;
    };
    const Harvest& harvest(std::uint64_t func) const;
    // mem_init that gives every word of the original's writable sections a value of its own: the address of a landing pad.
    const std::vector<guided::MemInit>& data_filled() const;

    // The footprints of the original's functions; null when it cannot be loaded.
    const Win32Footprints* footprints() const;
    // A run made for `func` (the original's, or its rebuild's beside it): whether each stayed in its footprint is remembered.
    bool note_run(std::uint64_t func, const emulate::native_trace::TraceRecord& record) const;
    void note_stray(std::uint64_t func) const;
    bool strayed(std::uint64_t func) const;

    // The original's runs of a function, kept across judgements: those that stayed in its footprint under that, the others under the program.
    // Held in memory from the first one asked for until keep_runs(), which files them: the end of the function's judgement.
    struct Runs {
        lane_common::KeptRuns by_footprint, by_program;
    };
    std::shared_ptr<Runs> runs(std::uint64_t func) const;
    void keep_runs(std::uint64_t func) const noexcept;

    mutable std::mutex lock;   // guards the caches below

private:
    mutable std::map<std::filesystem::path, std::pair<std::uint64_t, std::uint64_t>> spans_;
    mutable std::map<std::uint64_t, std::int64_t> insns_;
    mutable std::map<std::uint64_t, Harvest> harvest_;
    mutable std::optional<std::vector<guided::MemInit>> filled_;
    mutable std::optional<std::vector<std::pair<std::uint64_t, std::uint64_t>>> data_;
    mutable std::optional<std::vector<std::pair<std::uint64_t, std::uint64_t>>> fixed_;
    mutable std::set<std::uint64_t> strayed_;
    mutable std::map<std::uint64_t, std::shared_ptr<Runs>> runs_;
    mutable std::mutex footprints_lock_;
    mutable std::unique_ptr<const Win32Footprints> footprints_;
    mutable bool footprints_failed_ = false;
    mutable platforms::DecoderSet decoders_;
};

namespace win32 {

using Lane = Win32Lane;
struct Handlers {
    bool ran = false;          // a handler of the original's was run at least once
    std::string difference;    // what the rebuild did otherwise when one was; empty: nothing
};
using Vector = Win32Lane::Vector;
using Shape = Win32Lane::Shape;
using Context = Win32Lane::Context;

// ---- one run, as a fingerprint (win32_run.cpp)

// What a run is a function of, as text: its arguments, memory, what imports return, the registers at entry, the step limit.
std::string vector_text(const Vector& v);

// What a function with a `__try` does when an exception is raised in it, and its rebuild (emulate/exception_run); nothing for a function without one. The runs
// everything else is judged by give a function memory wherever it reads, and never come to its handlers.
std::optional<Handlers> handlers(const Context& context, const Win32Lane::Item& item);

// The landing pads the original called in a run, in order, with the dwords each took off the stack (-1-n: none, its caller took off n).
// A rebuild's run with each address of a rebuilt function (`original_of`: where it is -> where the original's is), returned, given to a call or stored, the
// original function's: a window procedure handed to Windows is the same one in both.
void name_functions_as_the_original(emulate::Run& run, const std::map<std::uint64_t, std::uint32_t>& original_of);
// An input as a rebuild's run is given it: where it has the address of one of the original's functions (`rebuilt_of`), the rebuilt one's.
Win32Lane::Vector with_functions_of_the_rebuild(const Win32Lane::Vector& v, const std::map<std::uint32_t, std::uint32_t>& rebuilt_of);
bool holds_a_function(const Win32Lane::Vector& v, const std::map<std::uint32_t, std::uint32_t>& rebuilt_of);   // whether that changes anything
std::vector<std::pair<std::string, std::int64_t>> pads_called(const compare::Fingerprint& original);

// Fingerprint one run of `func` in `module`. For a REBUILT image `rebuild_of` is the function's address in the original: its own statics are then
// left out of the comparison and the original's code is mapped beside it. An original's is kept across runs under the function's footprint, so that
// another program with the same one has it too; under the program's content hash where the run left the footprint.
compare::Fingerprint fingerprint(const Context& context, const std::filesystem::path& module, std::uint64_t func, const Vector& spec,
                                 std::optional<std::uint64_t> rebuild_of = std::nullopt);

// The original run on `spec` with its branches logged, or nothing when the run is not an observation (as fingerprint(): an error, or a call
// into nothing).
std::optional<guided::Observation> branch_run(const Context& context, std::uint64_t func, const Vector& spec);
// The same run as the emulator's record, with `shadow` (a symbolic shadow of the run: its inputs are the arguments, registers and memory) kept
// up beside it one instruction at a time; and what the guessing explorer reads of it.
std::optional<emulate::Run> observed_run(const Context& context, std::uint64_t func, const Vector& spec, emulate::native_shadow::Shadow* shadow = nullptr);
guided::Observation observation_of(const emulate::Run& run);

// A run with what happens in the stack kept (emulate::native_trace::StackLog), and the stack pointer it was entered with; nothing when it is no observation.
std::optional<emulate::Run> logged_run(const Context& context, const std::filesystem::path& module, std::uint64_t func, const Vector& spec, std::optional<std::uint64_t> rebuild_of,
                                       emulate::native_trace::StackLog& log, std::uint32_t& entered);

// ---- what a function hands on in its own frame (win32_records.cpp)

// An input as each side is given it.
struct Logged {
    Vector original, rebuilt;
};
// The first byte of a record or text in the function's frame that the rebuild has otherwise when the function hands its address to an import or to a function
// of the module; empty: none. The inputs are ones on which the two do the same as far as the fingerprints say. Left out are bytes the original has
// otherwise itself with something else left in the stack, and addresses are compared as those of arguments are.
std::string records(const Context& context, const Win32Lane::Item& item, const std::vector<Logged>& inputs);

// ---- inputs aimed at branches (win32_paths.cpp)

// Inputs chosen for THIS function. Generic inputs stop at the first guard (`if (msg != 0x4E) return`, `if (!g_initialised) return`), so most
// of a body never ran and was "verified" on its first few instructions. Candidates put each constant the function compares against into each
// argument, and set the globals it reads to non-zero values; a candidate is kept only if the ORIGINAL then runs instructions no earlier input
// reached. At most kMaxDirected. `reached`: what the fixed inputs reached.
std::vector<Vector> directed_vectors(const Context& context, std::uint64_t func, const std::set<std::int64_t>& reached, const Shape& shape);

// Inputs that take branches of the original no seed took (verify/guided).
std::vector<Vector> guided_vectors(const Context& context, std::uint64_t func, const std::vector<Vector>& seeds, const Shape& shape);

// (inputs, exploration): inputs taking paths of the original no seed took, found path by path, and how far the exploration got (none where
// the function could not be resolved or there is no lifter).
std::pair<std::vector<Vector>, std::shared_ptr<concolic::Stats>> explore_vectors(const Context& context, std::uint64_t func,
                                                                                std::vector<Vector> seeds, const Shape& shape);

// The directed inputs, then those found path by path (or guessed), seeded with every input run so far. `found` gets the exploration.
std::vector<Vector> directed_and_guided(const Context& context, std::uint64_t func, const std::set<std::int64_t>& reached, const Shape& shape,
                                        std::shared_ptr<concolic::Stats>* found = nullptr);

}  // namespace win32

}  // namespace cb::verify::lanes
