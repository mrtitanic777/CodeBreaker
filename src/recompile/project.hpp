// recompile/project.hpp -- `codebreaker recompile-project`: a recompiled Xbox 360 title as a PC project that builds.
//
//     codebreaker recompile-project <title> [-o <folder>] [--name N] [--title-files <dir>] [--build] [--check [seconds]]
//                                           [--runtime x360] [--translator xenonrecomp|pcode]
//
// `run_command` hands a title to recompile/x360project (C++ on CodeBreaker's Xbox 360 runtime), unpacking a package, disc image or
// folder first. XenonRecomp writes the C++ unless `--translator pcode` asks for the one recompiler (recompile/driver). What lies
// outside this module -- finding a title in a package or disc, the toolchain, the one recompiler's program writer -- is given as
// `CommandHooks`. (The rexglue project form this module also made was removed: docs/XBOX360_ENGINE.md, step 1.)
#pragma once

#include <cstddef>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>

#include "store/converted.hpp"
#include "core/bytes.hpp"
#include "recompile/x360project.hpp"

namespace cb::recompile::xenon {
struct Translation;   // recompile/xenon.hpp
}

namespace cb::recompile::project {

// A title found in a package, disc image or folder: its default.xex and its files.
struct TitleFiles {
    std::string name;
    std::string source;                                                  // what it was found in
    Bytes xex;                                                           // default.xex
    std::function<std::size_t(const std::filesystem::path&)> unpack;     // every file under the folder (once); how many it wrote
};

struct CommandHooks {
    x360project::Recompiler recompiler;                                  // XenonRecomp's tool chain and the writers of the project
    std::function<std::optional<TitleFiles>(const std::filesystem::path&)> locate_title;
    store::converted::Store store;                                        // the projects' folders
    std::filesystem::path pcode_sla;                                      // the Xenon's description, for --translator pcode
    // --translator pcode: the one recompiler's program writer (recompile/driver), counting what the p-code translator did into the
    // Translation it is given
    std::function<x360project::Recompiler::WriteProgram(std::shared_ptr<xenon::Translation>)> pcode_program;
};

// `codebreaker recompile-project <title> [-o <folder>] [--name N] [--title-files <dir>] [--build] [--check [seconds]]
// [--runtime x360] [--translator xenonrecomp|pcode]`. `say` gets each line of output. -> the exit code (2: usage, 1: no title found or
// the build failed). UsageError for a flag without its value.
int run_command(const CommandHooks& hooks, std::span<const std::string> args, const std::function<void(std::string_view)>& say);

}  // namespace cb::recompile::project
