// recompile/command.hpp -- the Xbox 360 recompiler's three commands, complete.
//
//     recompile <image or .xex> [--all] [--at ADDR --size N] [-o PATH] [--limit N] [-j N] [--check] [--runtime FOLDER]
//     recompile-project <title> [-o <folder>] [--name N] [--title-files <dir>] [--build] [--check [seconds]] [--runtime x360]
//     xenon-recompile <config.toml>
//
//     table.set("recompile", command::recompile_runner({.config = config}));
//     table.set("recompile-project", command::recompile_project_runner({.config = config}));
//     table.set("xenon-recompile", command::xenon_recompile_runner({.config = config}));
//
// `recompile` runs the p-code translator (recompile/pcode_emit, driver, standalone) on the Xenon's SLEIGH description: one function (`--at`,
// recompile/standalone) or the whole program as `recompile-project` writes it (`--all`, recompile/driver); `--check` compiles
// the output with clang-cl (the Visual Studio install) against the runtime's ppc_context.h. `recompile-project` is project::run_command, with
// everything it is given as a hook made from the configuration: images read through cb::formats (an .xex through its basefile, written by
// the xex engine), the Xenon vector decoder, the Converted folder of the project (setting converted), the title finder over the Xbox
// containers, and clang-cl (the same install) for `--check`. `xenon-recompile` writes a module again from its configuration in
// XenonRecomp's TOML (recompile/title_config: the Dashboard's modules, with their relocatable code, mid-assembly hooks and patches)
// through the same recompiler, into its out_directory_path.
#pragma once

#include <filesystem>
#include <functional>
#include <span>
#include <string>

#include "base/config.hpp"
#include "formats/powerpc_image.hpp"
#include "recompile/config.hpp"
#include "recompile/disassemble.hpp"
#include "recompile/discover.hpp"
#include "recompile/project.hpp"
#include "recompile/switches.hpp"
#include "recompile/x360project.hpp"

namespace cb::recompile::command {

struct Environment {
    cb::config::Config config;
};

// ---- an image, as each module reads it ----------------------------------------------------------------------------------

// A PowerPC image or an .xex (through its basefile, kept in the state folder).
formats::powerpc_image::Image read_image(const std::filesystem::path& file, const Environment& environment);

// What discovery and the recompiler read of an image.
discover::Image discovery_image(const formats::powerpc_image::Image& image);
// What the switch-table finder reads, and what the configuration reads.
switches::CodeImage code_image(const formats::powerpc_image::Image& image);
config::Title config_title(const formats::powerpc_image::Image& image);

// The Xenon's vector set, ahead of Capstone's reading.
disassemble::VectorDecoder vector_decoder();

// ---- the commands ---------------------------------------------------------------------------------------------------------------

int recompile(std::span<const std::string> args, const Environment& environment);
int recompile_project(std::span<const std::string> args, const Environment& environment);
// The project in `folder` built (x360project::build), or why it cannot be on this computer (no_tools and why).
x360project::BuildResult build_project(const std::filesystem::path& folder, const Environment& environment, const x360project::OnLine& on_line);
// The same, each line of output given to `say` (convert's Xbox 360 route) instead of printed.
int recompile_project(std::span<const std::string> args, const Environment& environment, const std::function<void(std::string_view)>& say);
int xenon_recompile(std::span<const std::string> args, const Environment& environment);

using Runner = std::function<int(std::span<const std::string>)>;
Runner recompile_runner(const Environment& environment);
Runner recompile_project_runner(const Environment& environment);
Runner xenon_recompile_runner(const Environment& environment);

}  // namespace cb::recompile::command
