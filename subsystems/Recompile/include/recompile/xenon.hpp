// recompile/xenon.hpp -- the Xbox 360 recompiler's tools: the Visual Studio install the recompiled code builds with, the runtime's context
// header, the synced output folder, and the PowerPC instruction tests.
//
//     Xenon xenon(config);
//     xenon.clang_cl();                      // the compiler of the recompiled code (clang-cl of the Visual Studio install)
//     sync_written(fresh, out_dir);          // a fresh output into a folder: only the changed files in, the stale ones out
//     xenon.instruction_tests();             // Xenia's PowerPC tests (and ours) through the one recompiler
//
// The one recompiler (recompile/driver, recompile/emit, the p-code translator recompile/pcode_emit, docs/xbox360/recompiler.md) turns each
// guest instruction into C++ on the runtime's PPCContext (src/xbox360/runtime/ppc_shared/ppc_context.h); the Xbox 360 runtime supplies the
// kernel, XAM, GPU, audio and input. XenonRecomp, whose output form it keeps, was retired on 2026-12-06 (audit item 35,
// work/audit-2026-12/35f/parity.md).
//
// The instruction tests assemble Xenia's tests (src/recompile/ppc_tests: inputs and the outputs measured on the console) with PowerPC
// binutils that know VMX128, write them with the one recompiler (recompile/ppc_tests), build them with clang-cl and run them: every printed
// line is a mismatch. The programs (the binutils, clang-cl) run through cb::process (a Job Object, a timeout).
#pragma once

#include <chrono>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "core/process.hpp"
#include "base/shipped.hpp"
#include "recompile/driver.hpp"
#include "recompile/emit.hpp"
#include "recompile/pcode_emit.hpp"

namespace cb::recompile::xenon {

namespace stdfs = std::filesystem;

// How a program is run: cb::process::run in production. The tests hand in an in-process stand-in that plays
// the binutils and clang-cl ... so that nothing has to be built or installed (and no fake .exe is dropped on
// disk for a virus scanner to judge).
using ToolRunner = std::function<process::ProcessResult(const process::ProcessSpec&)>;

// Where things are and which tools to use.
struct Config {
    stdfs::path checkout_root;                       // the CodeBreaker checkout
    stdfs::path state_dir;                           // where the instruction tests are built (ppc_tests)
    std::optional<stdfs::path> visual_studio;        // the Visual Studio install with clang-cl; found by vswhere if not set
    std::optional<stdfs::path> ppc_binutils;         // the folder with powerpc-none-elf-as / -objdump / -objcopy (instruction tests only)
    std::chrono::minutes tool_timeout{30};           // every program it starts (the binutils, clang-cl)
    std::chrono::minutes compile_timeout{120};       // clang-cl building the instruction tests
    ToolRunner runner;                               // empty: cb::process::run
};

// What the p-code translator did: the instructions it wrote, and what it declined (each a trap or a refusal).
struct Translation {
    std::size_t translated = 0;                      // instructions it wrote
    std::size_t declined = 0;                        // instructions it declined
    std::map<std::string, std::size_t> why;          // the reasons it declined, counted
    std::map<std::string, std::size_t> written;      // the mnemonics it wrote, counted
    std::map<std::string, std::size_t> declined_by;  // "mnemonic: reason" of what it declined, counted
};

// The p-code translator as the function writer (recompile/emit) asks it for an instruction, what it did counted into `counted`.
// CB_PCODE_ONLY (mnemonics, comma-separated) lets it write only those and CB_PCODE_EXCEPT all but those, declining the rest (for finding
// a translation that differs). `translator` must outlive what this returns.
emit::Translator pcode_translator(const pcode_emit::Translator& translator, std::shared_ptr<Translation> counted);

// The p-code translator on the description `sla` for the driver's threads (driver::write_program with Workers): a translator of its
// own for each, its counts into `counted` once all are written.
driver::Workers pcode_workers(const stdfs::path& sla, std::shared_ptr<Translation> counted);

// The environment vcvars64.bat sets up (the linker, the SDK's headers and libraries).
using Environment = std::map<std::string, std::string>;

// What sync_written did to the output folder.
struct SyncResult {
    std::size_t generated = 0;                       // files this run made
    std::size_t changed = 0;                         // of those, the ones whose content differs from what was there
    std::vector<std::string> stale;                  // names this run did not make, removed from the folder
};

// The files of `fresh` into `out_dir`: only those that changed are copied (the others keep their times, so builds stay incremental), and
// the files this run did not make go (a recompile that splits the code into fewer files would leave old ones defining functions twice).
SyncResult sync_written(const stdfs::path& fresh, const stdfs::path& out_dir);

struct InstructionTestOptions {
    std::vector<std::string> names;                  // only these tests; empty: all
    std::optional<stdfs::path> work;                 // where they are built; default <state>/ppc_tests
    std::string march = "haswell";                   // clang's -march for the tests
};

struct InstructionTestResult {
    std::size_t tested = 0;
    std::vector<std::string> skipped;                // tests of an instruction the translator does not write
    std::vector<std::string> mismatches;             // the lines the tests printed
    std::vector<std::string> failed;                 // the tests those lines belong to
    Translation translation;                         // what the p-code translator wrote
};

class Xenon {
public:
    explicit Xenon(Config config);

    const Config& config() const { return config_; }
    // src/recompile/ppc_tests: Xenia's tests (xenia/) and ours (own/)
    stdfs::path tests_dir() const { return config_.checkout_root / "subsystems" / "Recompile" / "src" / "ppc_tests"; }
    // the runtime's ppc_context.h, the header every program is written against
    stdfs::path context_header() const { return shipped::xbox360_root(config_.checkout_root, config_.state_dir) / "subsystems" / "Xbox360" / "src" / "xbox360" / "runtime" / "ppc_shared" / "ppc_context.h"; }
    // the SIMDe headers ppc_context.h includes
    stdfs::path simde_dir() const { return shipped::xbox360_root(config_.checkout_root, config_.state_dir) / "thirdparty" / "Bundled" / "simde"; }
    // the Xenon's SLEIGH description as the console computes (XENON_EXACT): what the p-code translator reads
    stdfs::path sla() const { return config_.checkout_root / "kernel" / "Core.Decompiler" / "src" / "decompile" / "engine" / "languages" / "ppc_64_xenonexact_be.sla"; }

    // The Visual Studio install that has clang-cl (the setting, else the newest vswhere finds). ToolError if none.
    stdfs::path visual_studio() const;
    // clang-cl.exe of that install. ToolError if it is not installed.
    stdfs::path clang_cl() const;
    // vcvars64's environment, read the first time it is asked for and kept.
    const Environment& msvc_env();

    // Xenia's PowerPC instruction tests (and ours) through the one recompiler, written by `translate` (each word decoded by `decode`).
    InstructionTestResult instruction_tests(const emit::Translator& translate, const driver::WordDecoder& decode,
                                            const InstructionTestOptions& options = {});
    // ... by the p-code translator on sla().
    InstructionTestResult instruction_tests(const InstructionTestOptions& options = {});

private:
    Config config_;
    std::optional<Environment> msvc_env_;
};

// Tests that are not run: a host-side helper, and one that needs a switch-table configuration test mode has not.
std::span<const std::string_view> skipped_instruction_tests();

// The out_directory_path of a configuration file's text, as the file gives it. nullopt if it has none.
std::optional<std::string> out_directory_path(std::string_view toml_text);

}  // namespace cb::recompile::xenon
