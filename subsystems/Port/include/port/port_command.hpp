// port/port_command.hpp -- the command `port SOURCE_DIR OUT_DIR`: a C program of the DOS compilers of 1982-1990 (its *.c, *.h and *.asm)
// made one that gcc, clang or Visual C++ of today builds, on Windows and Linux.
//
// SOURCE_DIR is read, never written. OUT_DIR gets the port: the sources as today's C, the platform layer (dosrt.c, dosrt.h), a build
// script, the program built, and PORT.md -- every change made and why, what the compiler still says, what could not be ported.
#pragma once

#include <filesystem>
#include <functional>
#include <optional>
#include <string>

#include "base/cache.hpp"
#include "core/cli.hpp"
#include "port/tool_run.hpp"
#include "port/verify.hpp"

namespace cb::port::tool {

struct PortEnvironment {
    std::filesystem::path data;               // config/port: compilers.json, runtimes/, platform/
    std::filesystem::path settings;           // settings.json: the user's own compilers (may be absent)
    cache::Cache* results = nullptr;          // where checks and objects are kept
    // The DOS emulator, for the period assembler (--asm16); made only when it is asked for.
    std::function<const verify::OriginalRunner&()> dos;
    std::function<void(const std::string& line)> say;   // a round's one-line account
    int jobs = 4;
    double max_memory_gb = 4;
};

struct PortOutcome {
    bool built = false;
    std::size_t files = 0, left_out = 0, errors = 0, warnings = 0;
    int rounds = 0;
    std::filesystem::path program;
    // `OUT: 7 files ported, 5 left out (the old runtime), 2 rounds; 0 errors, 40 warnings; BUILT ...`
    std::string line(const std::filesystem::path& out) const;
};

// The port made. `options.compiler` empty: the first of gcc, clang and msvc this computer has. NotFoundError for a source folder or a
// runtime that is not there, UsageError for a folder without C.
PortOutcome port_program(const Options& options, const PortEnvironment& environment);

// `port SOURCE_DIR OUT_DIR ...`; exit 0 when the port was built, 1 when not. `make` gives the environment when the command runs.
cli::Command port_command(std::function<PortEnvironment()> make);

}  // namespace cb::port::tool
