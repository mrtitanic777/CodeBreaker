// part.cpp -- what Port brings to CodeBreaker: its commands (base/part.hpp).
// cb-unity: alone (a program without parts must not link in what this one needs)
#include <memory>

#include "base/cache.hpp"
#include "base/part.hpp"
#include "base/shipped.hpp"
#include "core/log.hpp"
#include "core/parallel.hpp"
#include "exact/emu/native_dosexec.hpp"
#include "port/port_command.hpp"
#include "port/verify.hpp"

namespace cb::parts {

namespace {

constexpr CommandDoc kDocs[] = {
    {"port", "port <source folder> <out folder> [--compiler gcc|clang|msvc] [--runtime NAME] [--cases FILE]",
     "an old DOS program's C (1982-1990) made one that a compiler of today builds, for Windows and Linux"},
    {"port-check", "port-check <cases file> [--report FILE]", "an original DOS program and its port run on the same inputs, and what each shows and writes compared"},
};

std::shared_ptr<base::cache::Cache> results(const config::Config& config) {
    base::cache::Config c;
    c.state_dir = config.state("cache");
    c.shared_dir = config.path("build_cache").value_or(config.state("build_cache"));
    c.disabled = base::cache::Config::disabled_by_environment();
    return std::make_shared<base::cache::Cache>(std::move(c));
}

std::shared_ptr<const port::verify::OriginalRunner> dos_emulator(const config::Config& config) {
    return port::verify::CbdosRunner::load({.unicorn = exact::emu::native_dosexec::locate(config).unicorn});
}

cli::Command port_command(const Surroundings& around) {
    // (what the command uses lives as long as the command)
    struct Kept {
        std::shared_ptr<base::cache::Cache> cache;
        std::shared_ptr<const port::verify::OriginalRunner> dos;
    };
    return port::tool::port_command([around, kept = std::make_shared<Kept>()] {
        kept->cache = results(around.config);
        port::tool::PortEnvironment e;
        e.data = shipped::on_disk(around.config.config_root() / "port", around.config.state());
        e.settings = around.config.settings_file();
        e.results = kept->cache.get();
        e.dos = [around, kept]() -> const port::verify::OriginalRunner& {
            if (!kept->dos) kept->dos = dos_emulator(around.config);
            return *kept->dos;
        };
        e.say = [](const std::string& line) { err("{}\n", line); };
        e.jobs = parallel::workers(around.config.worker_policy());
        return e;
    });
}

// The check command keeps what it runs on: `services` points into it.
cli::Command check_command(const Surroundings& around) {
    struct Kept {
        std::shared_ptr<base::cache::Cache> cache;
        std::shared_ptr<const port::verify::OriginalRunner> dos;
        base::budget::Limits limits;
    };
    auto kept = std::make_shared<Kept>(Kept{results(around.config), dos_emulator(around.config), around.config.budget_limits()});
    cli::Command c = port::verify::command({.original = kept->dos.get(), .cache = kept->cache.get(), .limits = &kept->limits});
    c.name = "port-check";
    c.handler = [kept, run = std::move(c.handler)](const cli::Args& args) { return run(args); };
    return c;
}

void introduce(Commands& commands, const Surroundings& around) {
    commands.later("port", [around] { return port_command(around); });
    commands.later("port-check", [around] { return check_command(around); });
}

}  // namespace

extern const Part Port;
const Part Port{"Port", kDocs, introduce};

}  // namespace cb::parts
