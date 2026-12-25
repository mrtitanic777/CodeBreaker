// app/native_commands.cpp -- see native_commands.hpp.
#include "app/native_commands.hpp"

#include <memory>
#include <vector>

#include "app/analyze_command.hpp"
#include "app/convert.hpp"
#include "app/corpus_executables.hpp"
#include "app/mcp_program.hpp"
#include "app/parts.hpp"
#include "app/reach_command.hpp"
#include "app/regress.hpp"
#include "app/role_commands.hpp"
#include "app/state_commands.hpp"
#include "app/update.hpp"
#include "app/verbs.hpp"
#include "app/versions_command.hpp"
#include "app/window.hpp"
#include "base/cache_command.hpp"
#include "base/config.hpp"
#include "base/corpus.hpp"
#include "base/settings.hpp"
#include "base/tidy_state_command.hpp"
#include "core/error.hpp"
#include "core/log.hpp"
#include "engine/lane_kit.hpp"
#include "files/files.hpp"
#include "formats/inspect.hpp"
#include "jobs/workers.hpp"
#include "ui/mcp_command.hpp"
#include "ui/report.hpp"
#include "ui/serve.hpp"

namespace cb::app {

namespace {

// The corpus over the configuration's products: the lane of a file from cb::formats::detect.
std::shared_ptr<base::Corpus> corpus_of(const config::Config& config) {
    return std::make_shared<base::Corpus>(config.products(), base::standard_probes());
}

// The program's own commands: its window, what works over every part, and the state it keeps. What takes any looking for is found when the command
// runs, not for every command.
void introduce_own_commands(CommandTable& table, const cb::parts::Surroundings& around) {
    const config::Config& config = around.config;
    const std::shared_ptr<base::Corpus>& corpus = around.corpus;

    formats::inspect::InfoEnvironment info;
    info.resolve = around.retail();
    info.describe = [](const std::filesystem::path& file, const formats::inspect::DescribeHooks& hooks) { return files::describe(file, hooks); };
    table.set(formats::inspect::info_command(std::move(info)));

    // convert FILE [--out DIR]: the window's pipeline on the command line; app: the window itself
    table.set("convert", [](std::span<const std::string> args) -> int { return convert::run_command(args); });
    table.set("app", [](std::span<const std::string> args) -> int { return window::run(args, false); });

    // two builds compared function by function, work carried from the old build's results; how far CodeBreaker gets with every program of the corpora
    table.set(versions_command::command(versions_command::Environment{config, corpus}));
    table.later("reach", [around] { return reach_command::command(reach_command::Environment{around.config, around.corpus}); });
    table.set(corpus_executables::command(corpus_executables::Environment{corpus}));

    {   // analyze: the analyses of a module and the facts they file; observe's runs go out to worker processes when this program hosts them
        std::optional<jobs::WorkerLauncher> workers;
        if (engine::hosting_workers()) workers = jobs::WorkerLauncher::for_this_program();
        table.set(analyze_command::command(analyze_command::Environment{config, corpus, std::move(workers)}));
    }

    // mcp, serve: the MCP server and the local service the terminal UI talks to; report: one page about a program to read or share
    table.set(ui::mcp_command::command(ui::mcp_command::Environment{config, corpus, {}, mcp_program()}));
    table.set(ui::serve::command(ui::serve::Environment{config, corpus, {}, mcp_program()}));
    table.set(ui::report::command(ui::report::Environment{config, corpus, mcp_program()}));

    // the result cache, the state folder's clean-up, the milestone regression, a newer CodeBreaker, the effective settings
    table.set(base::cache::command(base::cache::CommandEnvironment{base::cache::settings_of(config), {}}));
    table.set(base::tidy_state::command(base::tidy_state::environment_of(config)));
    table.set(regress::command(config));
    table.set("update", update::command);
    table.set(base::settings::command(base::settings::Environment{&config}));

    // over the state folder (state_commands.hpp)
    for (const char* name : {"names", "knowledge", "coverage", "progress", "facts", "origin", "driver-services"})
        table.later(name, [name, around] {
            for (cli::Command& c : state_commands(around.config, around.corpus))
                if (c.name == name) return std::move(c);
            throw UsageError(std::string("no command ") + name);
        });
}

}  // namespace

void register_native_commands(CommandTable& table, std::shared_ptr<base::Corpus> corpus) {
    const cb::parts::Surroundings around{config::current(), corpus};
    introduce_own_commands(table, around);
    for (const cb::parts::Part* part : parts()) part->introduce(table, around);

    // the verbs over everything above: convert, inspect, extract, build, check, compare, corpus, lookup, xbox (and cache taking in tidy-state)
    verbs::register_verbs(table);
    // the front door of each role: disassemble, assemble, compile, link (and decompile for any input)
    roles::register_role_commands(table, corpus);
}

int run_native_command(std::span<const std::string> args, const std::function<void(CommandTable&)>& add_commands) {
    std::shared_ptr<base::Corpus> corpus = corpus_of(config::current());
    Environment env;
    env.use_corpus = [corpus](const std::string& name) { corpus->use(name); };
    env.corpus_names = [corpus] { return corpus->names(); };
    CommandTable table(std::move(env));
    register_native_commands(table, corpus);
    if (add_commands) add_commands(table);
    const int code = table.main(std::vector<std::string>(args.begin(), args.end()));
    flush_out();
    return code;
}

}  // namespace cb::app
