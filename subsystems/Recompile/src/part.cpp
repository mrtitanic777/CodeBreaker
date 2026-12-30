// part.cpp -- what Recompile brings to CodeBreaker: its commands and the files it understands (base/part.hpp).
// cb-unity: alone (a program without parts must not link in what this one needs)
#include <algorithm>
#include <fstream>
#include <utility>

#include "base/config.hpp"
#include "base/part.hpp"
#include "core/fs.hpp"
#include "core/text.hpp"
#include "recompile/command.hpp"
#include "recompile/sdk_import.hpp"
#include "recompile/title.hpp"
#include "recompile/xenon_tools.hpp"

namespace cb::parts {

namespace stdfs = std::filesystem;
using convert::NotConvertible;
using convert::Plan;
using convert::Compiled;
using convert::Reporter;
using convert::Route;
using convert::State;

namespace {

constexpr CommandDoc kDocs[] = {
    {"recompile", "recompile <image or .xex> --all [-o FOLDER]", "an Xbox 360 program as C++ that runs on a PC (every function; --at ADDR --size N for one; --check compiles it)"},
    {"recompile-project", "recompile-project <title> [--check [s]]", "an Xbox 360 title (a .xex, package, disc image or folder) as a project that builds and runs on a PC (docs/xbox360/games.md)"},
    {"xenon-recompile", "xenon-recompile <config.toml>", "XenonRecomp on a configuration, its output folder synced (changed files in, stale ones out): what a build runs, the Xbox 360 Dashboard's modules too"},
    {"xex-basic", "xex-basic <file.xex> <out.xex>", "the unencrypted, basic-compressed form XenonRecomp reads"},
    {"x360-image", "x360-image <file.xex> <out.x3m>", "the module image (.x3m) of a system module (xam.xex, huduiskin.xex): the data the Xbox 360 runtime reads from it"},
    {"x360-sdk-import", "x360-sdk-import [--sdk DIR] [--force]", "facts read from your own Xbox 360 SDK (export ordinals, constants, structure layouts), written to your state folder only"},
    {"xenon-config", "xenon-config <basic.xex> <out.toml>", "a module's XenonRecomp configuration (--out-dir, --switch-tables, --file-path)"},
    {"switch-tables", "switch-tables <basic.xex> <out.toml>", "its switch tables (with XenonAnalyse's)"},
};

void introduce(Commands& commands, const Surroundings& around) {
    const recompile::command::Environment environment{around.config};
    commands.set("recompile", recompile::command::recompile_runner(environment));
    commands.set("recompile-project", recompile::command::recompile_project_runner(environment));
    commands.set("xenon-recompile", recompile::command::xenon_recompile_runner(environment));
    commands.set(recompile::sdk_import::command(environment));   // (docs/xbox360/runtime.md 3)
    for (cli::Command& c : recompile::xenon_tools::commands(recompile::xenon_tools::Environment{around.config})) commands.set(std::move(c));
}

// An Xbox 360 title: a .xex, or a file (a LIVE/CON package, a disc image) whose volume holds default.xex at its top. Folders are left to
// `convert --project`, which searches them.
bool xbox360_title(const stdfs::path& input) {
    std::error_code ec;
    if (!stdfs::is_regular_file(input, ec)) return false;
    try {
        char head[4] = {};
        std::ifstream file(input, std::ios::binary);
        if (file.read(head, 4) && std::string_view(head, 4) == "XEX2") return true;
        return recompile::title::locate(input).has_value();
    } catch (const std::exception&) {
        return false;
    }
}

// An Xbox 360 title as `convert --project` writes it: the whole program recompiled to C++ on CodeBreaker's Xbox 360 runtime, a project
// with its Build- and Play- scripts and the title's files in assets/; then the project is built where it lies.
Route xbox360_route() {
    Route route;
    route.name = "xbox360-project";
    route.stages = {State::Opening, State::Translating};
    route.weights = {{State::Opening, 2}, {State::Translating, 20}, {State::Building, 75}};
    route.run = [](Reporter& r, const stdfs::path& input, const stdfs::path& work) {
        r.enter(State::Opening);
        r.count(1, 1, fs::to_text(input.filename()));
        r.enter(State::Translating);
        const std::vector<std::string> args = {fs::to_text(input), "-o", fs::to_text(work)};
        std::string said;
        const int code = recompile::command::recompile_project(args, recompile::command::Environment{config::current()}, [&](std::string_view line) {
            // (where the project is and its scripts: said of the folder it is written in before it moves to its own)
            if (!line.starts_with("  -> ") && !line.starts_with("  build: ") && !line.starts_with("  play: ")) said += std::string(line) + "\n";
            r.count(0, 1, line);
        });
        r.check();
        if (code != 0) throw NotConvertible(said.empty() ? std::string("The Xbox 360 title could not be recompiled.") : said);
        r.note(said);
    };
    // A build that cannot be made or fails leaves the project, which is whole: the person is told, and can run its Build- script.
    route.build = [](Reporter& r, const stdfs::path& out) {
        r.compiled({Compiled::State::Stopped, {}, "The C++ project is complete: its Build- script goes on from where this stopped."});
        r.count(0, 1, "setting up the build");
        recompile::x360project::BuildProgress progress;
        const recompile::x360project::BuildResult built =
            recompile::command::build_project(out, recompile::command::Environment{config::current()}, [&](std::string_view line) {
                r.check();
                if (progress.read(line)) r.count(progress.done, std::max<std::size_t>(progress.total, 1), progress.detail);
            });
        if (built.ok) {
            stdfs::path program, play;
            for (const stdfs::directory_entry& entry : stdfs::directory_iterator(out)) {
                const std::string file = fs::to_text(entry.path().filename());
                if (!file.starts_with("Play-") || !file.ends_with(".bat")) continue;
                play = entry.path().filename();
                program = stdfs::path("build") / fs::from_text(file.substr(5, file.size() - 9) + ".exe");
            }
            r.compiled({Compiled::State::Built, program, "Ready to try: start " + fs::to_text(play) + ". It has not been run yet, and not every game plays through."});
        } else if (built.no_tools) {
            r.compiled({Compiled::State::NotTried, {}, built.why + " Then run the Build- script in the game's folder."});
        } else {
            const std::string words = built.first_error.empty() ? std::string("The compiler stopped without naming an error.")
                                                                : "The first error: " + std::string(text::trim(built.first_error));
            r.compiled({Compiled::State::Failed, {}, words + " (All it said is in reports/build.log.) The C++ project is complete: its Build- script tries again."});
        }
    };
    return route;
}

std::optional<Plan> claim_last(const convert::File& file) {
    if (!xbox360_title(file.path)) return std::nullopt;
    Plan plan;
    plan.what = file.format.empty() ? "Xbox 360 game" : file.format;
    plan.language = "An Xbox 360 game: it comes back as a C++ project for a PC and is compiled (Build- and Play- scripts beside it).";
    plan.route = xbox360_route();
    return plan;
}

}  // namespace

extern const Part Recompile;
const Part Recompile{"Recompile", kDocs, introduce, nullptr, claim_last};

}  // namespace cb::parts
