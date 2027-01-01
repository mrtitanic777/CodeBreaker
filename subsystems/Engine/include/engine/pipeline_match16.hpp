// engine/pipeline_match16.hpp -- `match` and `score16` for a 16-bit Windows module: the production assembly of verify/authored/match16
// (internal to source/pipeline_*.cpp).
//
// What match16::run is given -- the toolchain (Microsoft C 6.0a on the DOS executive, or Visual C++ 1.52c's C 8.00c, which runs on Windows itself), the
// original's functions with the places a loader fills in masked, each function said several ways (the passes of build/msc6) -- is made here from the
// settings, the lane kit's decompiler and the module's file. `Match16Run` is everything the run leaves for `score16`, which compiles the same C
// with WinCompiler and sets the three beside the original.
#pragma once

#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "core/cli.hpp"
#include "engine/pipeline_world.hpp"
#include "symbols/libraries/package.hpp"
#include "verify/authored/match16.hpp"

namespace cb::engine::pipeline {

struct Match16Options {
    std::optional<std::string> flags;      // every segment is built with these switches (by the first compiler)
    std::optional<std::string> compiler;   // "msc6" or "msvc152": the only compiler; nothing is remembered
    std::size_t first = 0;                 // only the first N functions (0: all)
    bool choose = false;                   // find the settings again though an earlier run remembered them
    bool sdk = false;                      // say the Windows calls through WINDOWS.H's prototypes
    bool fold = true;                      // fold the decompiler's temporaries back (and join far parameters, split the frame)
    bool wine = false;                     // type the imports as Wine's .spec files do
    int search = 0;                        // rounds of rewrites of the last bytes of the near misses
    std::optional<std::filesystem::path> replay;   // an earlier `--json`: each function compiled once, as it found
};

struct Match16Run {
    verify::authored::match16::Result result;
    std::vector<verify::authored::match16::Function> functions;   // the functions judged, in the module's order
    std::string header;                                           // the module's header as the compiler was given it (before the SDK's)
    std::unique_ptr<verify::authored::match16::Toolchain> toolchain;
};

// Runs the match of `module` (an NE file). `log` hears each line the run says as it goes. UsageError when Microsoft C is not set up.
Match16Run run_match16(World& world, const std::filesystem::path& module, const Match16Options& options, const verify::authored::match16::Log& log);

// Which of `functions` are the compiler's run-time library, linked and not written: each of `routines` (a library's routines, each named
// "LIBRARY.LIB:name", with the places the linker fills in masked) is set beside the start of each function, the longest routine that fits names it.
// function name -> the routine's name.
std::map<std::string, std::string> identify_run_time_library(std::vector<symbols::libraries::Function> routines,
                                                              std::span<const verify::authored::match16::Function> functions);

// `match <16-bit module> ...`: runs it and prints the result.
int match16_command(World& world, const std::filesystem::path& module, const cli::Args& args);

}  // namespace cb::engine::pipeline
