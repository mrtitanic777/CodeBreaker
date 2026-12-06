// recompile/xenon_tools.hpp -- the four commands the Xbox 360 projects of other tools run to prepare a title for the recompiler and a port:
//
//     xex-basic <file.xex> <out.xex>                    the unencrypted, basic-compressed form (what a recompile project keeps)
//     x360-image <file.xex> <out.x3m>                   a module image file (formats/x360_module_image.hpp): a system module's
//                                                       (xam.xex, huduiskin.xex), for the data the runtime reads from it
//     xenon-config <basic.xex> <out.toml> [--out-dir D] [--switch-tables F] [--file-path F]
//                                                       the recompile configuration of a module (config.hpp's `make`: what
//                                                       `xenon-recompile` reads)
//     switch-tables <basic.xex> <out.toml>              its switch tables: the finder's (switches.hpp), which walks back from every
//                                                       `bctr`
//
// They are what the Dashboard's game-preparation scripts and the like run as commands of the program. Each writes its output whole or not at
// all (to `<out>.part`, then renamed), its folder made. The state folder comes from the settings.
#pragma once

#include <vector>

#include "core/cli.hpp"
#include "recompile/command.hpp"

namespace cb::recompile::xenon_tools {

using Environment = cb::recompile::command::Environment;

cli::Command xex_basic_command(const Environment& environment);
cli::Command x360_image_command(const Environment& environment);
cli::Command xenon_config_command(const Environment& environment);
cli::Command switch_tables_command(const Environment& environment);

// The four, in the order above.
std::vector<cli::Command> commands(const Environment& environment);

}  // namespace cb::recompile::xenon_tools
