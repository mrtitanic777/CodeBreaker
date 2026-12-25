// part.cpp -- what Engine brings to CodeBreaker: its commands (base/part.hpp).
// cb-unity: alone (a program without parts must not link in what this one needs)
#include <memory>
#include <utility>

#include "base/part.hpp"
#include "engine/pipeline.hpp"
#include "engine/source_commands.hpp"

namespace cb::parts {

namespace {

constexpr CommandDoc kDocs[] = {
    {"build", "build FOLDER [--against F] [--out DIR]", "make a program again from its source folder, and check it against the original"},
    {"module", "module <name> [--no-verify]", "reconstruct one module: decompile, build, judge, write its source"},
    {"scoreboard", "scoreboard", "rewrite the scoreboard from stored results"},
    {"place", "place <module> ... | --all", "where each module's source goes in the source tree"},
    {"sweep", "sweep [options]", "reconstruct and judge every module (resumable)"},
    {"decompile", "decompile <name or file> [--out FILE]", "CodeBreaker's decompiler: any program to source (a DOS/Windows module to C; a console, Xbox 360, Java or .NET program as `convert` makes it)"},
    {"measure", "measure <name>", "reconstruct and judge one module; writes nothing to the tree"},
    {"match", "match <module> [--try]", "optional: does a period compiler give the original's bytes back?"},
    {"repair", "repair <module>", "move each function toward the authored bytes (behaviour-preserving)"},
    {"teeth", "teeth <module>", "break functions the judge passed, on purpose: does it notice?"},
    {"score16", "score16 [options]", "the 16-bit gate's scoreboard: each 16-bit module's C beside its own assembly"},
    {"vxd", "vxd <tool> ...", "a driver as the driver kit's macro source; build and compare it"},
    {"ne-asm", "ne-asm <tool> ...", "16-bit hand-written assembly as cMacros source; build and compare it"},
    {"driver-source", "driver-source <driver>", "a driver's assembly source from its image, built and checked"},
    {"dos-source", "dos-source <program>", "a real-mode program's assembly source, built and compared"},
    {"dos-build", "dos-build <folder> [--against F]", "that program made again from its source folder alone"},
    {"boot-floppy", "boot-floppy", "the Win95 Setup boot floppy, made from the rebuilt files"},
    {"driver-judge", "driver-judge <rebuilt> <orig>", "run every entry point of both drivers and compare"},
};

void introduce(Commands& commands, const Surroundings& around) {
    // the source lanes' commands (Production finds its tools when a command runs)
    const auto production = std::make_shared<engine::source_commands::Production>(around.config, around.corpus);
    commands.set("vxd", [production](std::span<const std::string> args) -> int { return production->vxd()(args); });
    commands.set("ne-asm", [production](std::span<const std::string> args) -> int { return production->ne_asm()(args); });
    commands.set("driver-source", [production](std::span<const std::string> args) -> int { return production->driver_source()(args); });
    commands.set("dos-source", [production](std::span<const std::string> args) -> int { return production->dos_source()(args); });
    commands.later("dos-build", [production] { return production->dos_build(); });
    commands.later("boot-floppy", [production] { return production->boot_floppy(); });
    commands.later("driver-judge", [production] { return production->driver_judge(); });
    // from a module to its judged source
    for (cli::Command& c : engine::pipeline::commands(engine::pipeline::Environment{around.config, around.corpus})) commands.set(std::move(c));
}

}  // namespace

extern const Part Engine;
const Part Engine{"Engine", kDocs, introduce};

}  // namespace cb::parts
