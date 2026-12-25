// app/native_commands.cpp -- see native_commands.hpp.
#include "app/native_commands.hpp"

#include <algorithm>
#include <array>
#include <memory>
#include <mutex>
#include <vector>

#include <nlohmann/json.hpp>

#include "app/convert.hpp"
#include "app/role_commands.hpp"
#include "app/verbs.hpp"
#include "app/window.hpp"
#include "analyze/dos_functions.hpp"
#include "base/config.hpp"
#include "base/settings.hpp"
#include "base/corpus.hpp"
#include "platforms/converted.hpp"
#include "base/cache_command.hpp"
#include "app/corpus_executables.hpp"
#include "base/tidy_state_command.hpp"
#include "app/regress.hpp"
#include "app/state_commands.hpp"
#include "java/judge_c_java_command.hpp"
#include "translate/judge_cs_cpp_command.hpp"
#include "translate/translation_score.hpp"
#include "translate/judge_py_cpp_command.hpp"
#include "conform/conform.hpp"
#include "analyze/ppc_calls.hpp"
#include "build/boot_image.hpp"
#include "build/disc_image.hpp"
#include "toolchain/x86asm/command.hpp"
#include "exact/emu/dos_run_command.hpp"
#include "build/period16.hpp"
#include "source/xex_edit.hpp"
#include "core/json.hpp"
#include "files/files.hpp"
#include "formats/fonts.hpp"
#include "formats/gfx.hpp"
#include "formats/media.hpp"
#include "formats/xbox/system_ui.hpp"
#include "formats/xex_imports.hpp"
#include "toolchain/vxd/driver.hpp"
#include "build/resources.hpp"
#include "build/source_score.hpp"
#include "app/reach_command.hpp"
#include "symbols/flat_thunk.hpp"
#include "toolchain/watcom.hpp"
#include "core/error.hpp"
#include "engine/lane_kit.hpp"
#include "exact/command.hpp"
#include "jobs/workers.hpp"
#include "core/fs.hpp"
#include "core/log.hpp"
#include "formats/cab_command.hpp"
#include "formats/capture/capture_command.hpp"
#include "formats/detect.hpp"
#include "formats/dos.hpp"
#include "formats/inspect.hpp"
#include "formats/upx_command.hpp"
#include "formats/xbox/crypto/tools.hpp"
#include "formats/xbox/disc_command.hpp"
#include "formats/xbox/heavyiron.hpp"
#include "formats/xbox/nand360/command.hpp"
#include "formats/xex.hpp"
#include "invert/production.hpp"
#include "java/tools.hpp"
#include "recompile/command.hpp"
#include "recompile/sdk_import.hpp"
#include "recompile/xenon_tools.hpp"
#include "engine/source_commands.hpp"
#include "source/dos_writer.hpp"
#include "engine/pipeline.hpp"
#include "source/le_writer.hpp"
#include "source/ne_writer.hpp"
#include "source/pe_writer.hpp"
#include "symbols/demangle.hpp"
#include "symbols/dos_interrupts.hpp"
#include "symbols/driver_services.hpp"
#include "app/analyze_command.hpp"
#include "app/update.hpp"
#include "app/versions_command.hpp"
#include "naming/identify.hpp"
#include "symbols/program_commands.hpp"
#include "app/mcp_program.hpp"
#include "invert/draft_model.hpp"
#include "ui/mcp_command.hpp"
#include "ui/report.hpp"
#include "ui/serve.hpp"
#include "xna/command.hpp"
#include "symbols/prototypes.hpp"
#include "knowledge/package.hpp"
#include "knowledge/reads.hpp"
#include "core/text.hpp"

namespace cb::app {

namespace {

// The console's ordinal names: the knowledge base's xbox360 ordinals (config/knowledge/xbox360/ordinals.json).
formats::xex_imports::OrdinalNames console_ordinal_names(const config::Config&) {
    return [](std::string_view library, std::uint32_t ordinal) -> std::optional<std::string> {
        return knowledge::standard().export_name("xbox360", library, ordinal);
    };
}

// The corpus over the configuration's products: the lane of a file from cb::formats::detect.
std::shared_ptr<base::Corpus> corpus_of(const config::Config& config) {
    return std::make_shared<base::Corpus>(config.products(), base::standard_probes());
}

toolchain::watcom::OpenWatcom ft_openwatcom_of(const config::Config& config) {
    return toolchain::watcom::OpenWatcom::from_settings(config.text("openwatcom"));
}

// `cab` and `unpack` are formats' work (formats/cab_command.hpp, formats/upx_command.hpp); here they are only the commands.
int unpack_command(std::span<const std::string> argv) { return formats::upx::run_command(argv); }

// `capture` runs a program and reads its decrypted image back as a PE (formats/capture/capture_command.hpp).
int capture_command(std::span<const std::string> argv) { return formats::capture::run_command(argv); }

int cab_command(std::span<const std::string> argv) { return formats::cab::run_command(argv); }

// A command whose surroundings (tools, corpus scans) are found only when it runs: `make` builds it then, and it runs as
// its own table would run it.
void lazy_command(CommandTable& table, std::string name, std::function<cli::Command()> make) {
    table.set(name, [name, make = std::move(make)](std::span<const std::string> args) -> int {
        CommandTable one{Environment{}};
        one.set(make());
        std::vector<std::string> line{name};
        line.insert(line.end(), args.begin(), args.end());
        return one.run(line);
    });
}

// The same for a command that reads its own command line: `make` gives its runner when it runs.
void lazy_runner(CommandTable& table, std::string name, std::function<std::function<int(std::span<const std::string>)>()> make) {
    table.set(name, [make = std::move(make)](std::span<const std::string> args) -> int { return make()(args); });
}

}  // namespace

void register_native_commands(CommandTable& table, std::shared_ptr<base::Corpus> corpus) {
    formats::inspect::InfoEnvironment env;
    env.resolve = [corpus](std::string_view name) -> std::optional<std::filesystem::path> { return corpus->retail(name); };
    env.describe = [](const std::filesystem::path& file, const formats::inspect::DescribeHooks& hooks) { return files::describe(file, hooks); };
    table.set(formats::inspect::info_command(std::move(env)));

    const config::Config& config = config::current();

    // flat-thunk: the period tools from the settings, the SDK prototypes read from the headers when first asked.
    // (Each command's surroundings are found when that command runs, not for every command: no start-up cost for the others.)
    lazy_command(table, "flat-thunk", [corpus, &config] {
        build::flat_thunk::Services ft;
        std::filesystem::path reference;
        try {
            reference = corpus->reference();
        } catch (const Error&) {   // no reference folder: flat-thunk says so when it needs one
        }
        if (!reference.empty()) ft.locations.reference_roots.push_back(reference);
        ft.locations.period_compiler = config.path("period_compiler").value_or(std::filesystem::path{});
        ft.locations.openwatcom = toolchain::watcom::OpenWatcom::from_settings(config.text("openwatcom"));
        ft.retail = [corpus](std::string_view name) -> std::optional<std::filesystem::path> { return corpus->retail(name); };
        const std::filesystem::path ow_root = ft.locations.openwatcom.root();
        ft.sdk = [ow_root, reference] {
            const auto folders = symbols::prototypes::HeaderFolders::standard(ow_root, reference);
            return build::flat_thunk::sdk_prototypes(symbols::prototypes::PrototypeTable(symbols::prototypes::read_headers(folders)));
        };
        return build::flat_thunk::command(std::move(ft));
    });

    // driver-build: OpenWatcom's wasm/wlink against the Windows 95 DDK's 32-bit includes; originals from the corpus
    lazy_command(table, "driver-build", [corpus, &config] {
        build::driver::Environment dr;
        std::filesystem::path design_reference;
        try {
            design_reference = corpus->design_dir() / "reference";
        } catch (const Error&) {
        }
        const std::filesystem::path kit = symbols::driver_services::find_include_dir(config.text("driver_kit"), design_reference);
        dr.tools = build::driver::find_tools(ft_openwatcom_of(config), kit, config.state());
        dr.retail = [corpus](std::string_view name) -> std::optional<std::filesystem::path> { return corpus->retail(name); };
        for (const auto& [name, copies] : *corpus->index())
            if (!copies.empty() && formats::detect::holds_drivers(copies.front())) dr.corpus_drivers.push_back(copies.front());
        std::sort(dr.corpus_drivers.begin(), dr.corpus_drivers.end(), [](const auto& a, const auto& b) {
            std::error_code ea, eb;
            const auto sa = std::filesystem::file_size(a, ea), sb = std::filesystem::file_size(b, eb);
            return sa != sb ? sa < sb : fs::to_text(a) < fs::to_text(b);
        });
        dr.state = config.state();
        return build::driver::command(dr);
    });

    // convert FILE [--out DIR]: the window's pipeline on the command line; app: the window itself
    table.set("convert", [](std::span<const std::string> args) -> int { return convert::run_command(args); });
    table.set("app", [](std::span<const std::string> args) -> int { return window::run(args, false); });

    // demangle <name> ...: each name readable, or said to be not readable
    table.set("demangle", [](std::span<const std::string> args) -> int {
        if (args.empty() || args[0] == "--help" || args[0] == "-h") {
            out("usage: codebreaker demangle <name> [<name> ...]\n");
            return args.empty() ? kExitUsage : kExitOk;   // (--help is a success)
        }
        for (const std::string& name : args) {
            if (symbols::demangle::parse(name) || !name.starts_with('?')) out("{}\n", symbols::demangle::readable(name));
            else out("{}  (not readable)\n", name);
        }
        return kExitOk;
    });

    // dos-interrupts [<interrupt> [<AH> [<AL>]]]: the knowledge base's DOS and BIOS interrupt services (config/symbols/dos_interrupts.json)
    table.set("dos-interrupts", [](std::span<const std::string> args) -> int {
        return symbols::dos_interrupts::run(symbols::dos_interrupts::ServiceTable::standard(), args);
    });

    // dos-functions <program> [--all]: the functions found in a real-mode program, and the interrupt services it calls
    table.set("dos-functions", [corpus](std::span<const std::string> args) -> int {
        if (args.empty() || args[0] == "--help" || args[0] == "-h") {
            out("usage: codebreaker dos-functions <program> [--all]\n");
            return args.empty() ? kExitUsage : kExitOk;
        }
        const std::filesystem::path path = corpus->resolve(args[0]);
        const std::string name = fs::to_text(path.filename());
        const formats::dos::Program program = formats::dos::read_program(fs::read_file(path), name);
        const analyze::dos_functions::Analysis analysis = analyze::dos_functions::discover(program);
        const bool all = std::find(args.begin(), args.end(), "--all") != args.end();
        const symbols::dos_interrupts::ServiceTable& services = symbols::dos_interrupts::ServiceTable::standard();
        for (const std::string& line : analyze::dos_functions::report(name, program, analysis, all, services)) out("{}\n", line);
        return kExitOk;
    });

    // cab list|extract|create: Microsoft cabinets, with no outside tool
    table.set("cab", [](std::span<const std::string> argv) -> int { return cab_command(argv); });
    table.set("unpack", [](std::span<const std::string> argv) -> int { return unpack_command(argv); });

    // capture <program> [args] | capture --pid N: run a program, read its decrypted image, write a PE (for protected/self-unpacking exes)
    table.set("capture", [](std::span<const std::string> argv) -> int { return capture_command(argv); });

    // le-source <driver> [--out DIR]: a VxD as NASM source that reassembles to it (built by x86asm; out under <state>/le_source)
    source::le_writer::Environment le_env;
    le_env.state = config.state();
    table.set("le-source", [le_env](std::span<const std::string> args) -> int {
        return source::le_writer::command(args, le_env, [](std::string_view line) { out("{}\n", line); });
    });

    // pe-source / ne-source <program> [--out DIR] [--keep-stub]: a Windows module as NASM source that reassembles to it; its DOS
    // stub written by the DOS writer (OpenWatcom's wasm/wlink, the probes kept in <state>/assembly_probes.json)
    const auto stub_finder = [&config] {
        return source::dos_writer::stub_finder(
            source::dos_writer::options_for(ft_openwatcom_of(config), config.state() / "assembly_probes.json"));
    };
    table.set("pe-source", [le_env, stub_finder](std::span<const std::string> args) -> int {
        source::pe_writer::Environment env{le_env.state, stub_finder()};
        return source::pe_writer::command(args, env, [](std::string_view line) { out("{}\n", line); });
    });
    table.set("ne-source", [le_env, stub_finder](std::span<const std::string> args) -> int {
        source::ne_writer::Environment env{le_env.state, stub_finder()};
        return source::ne_writer::command(args, env, [](std::string_view line) { out("{}\n", line); });
    });

    // resources <module> ... [--out DIR]: a module's resources as .rc and files, compiled with OpenWatcom's wrc and compared;
    // without --out into the module's project folder (Converted/<name>/assets/resources/)
    lazy_command(table, "resources", [corpus, &config] {
        build::resources::Environment env;
        env.open_watcom = ft_openwatcom_of(config);
        env.retail = [corpus](std::string_view name) -> std::optional<std::filesystem::path> { return corpus->retail(name); };
        const std::filesystem::path converted = config.converted_root();
        env.project = [converted](const std::filesystem::path& binary) { return store::converted::Store(converted).project(binary); };
        return build::resources::command(env);
    });

    // source-score <curated> <form>: a module's source form against its hand-curated C, by kind of gap
    table.set(build::source_score::command());

    // identify <module> | --learn WHAT=FILE...: a module's runtime-library functions and its compiler (it opens the knowledge base and
    // the corpus's modules when it runs)
    table.set(naming::identify::command(symbols::Environment{corpus.get(), &config}));

    // versions <old> <new> ...: two builds compared function by function, work carried from the old build's results
    table.set(app::versions_command::command(app::versions_command::Environment{config, corpus}));

    // reach ...: how far CodeBreaker gets with every program of the corpora
    lazy_command(table, "reach", [&config, corpus] { return app::reach_command::command(app::reach_command::Environment{config, corpus}); });

    // vxd, ne-asm, driver-source, dos-source, dos-build, driver-judge: the source lanes' commands (engine::source_commands::Production
    // finds its tools when a command runs)
    const auto production = std::make_shared<engine::source_commands::Production>(config, corpus);
    table.set("vxd", [production](std::span<const std::string> args) -> int { return production->vxd()(args); });
    table.set("ne-asm", [production](std::span<const std::string> args) -> int { return production->ne_asm()(args); });
    table.set("driver-source", [production](std::span<const std::string> args) -> int { return production->driver_source()(args); });
    table.set("dos-source", [production](std::span<const std::string> args) -> int { return production->dos_source()(args); });
    // x86asm, CodeBreaker's own assembler, as nasm.exe was (NASM 3.02 with the MASM mode): `codebreaker nasm -f bin x.asm`
    table.set("nasm", [](std::span<const std::string> args) -> int { return build::x86asm::run_nasm_command(args); });
    lazy_command(table, "dos-build", [production] { return production->dos_build(); });
    lazy_command(table, "boot-floppy", [production] { return production->boot_floppy(); });
    lazy_command(table, "driver-judge", [production] { return production->driver_judge(); });

    // exact <PROJECT> <stage> ...: the exact-match stages (toolchains, library, carve, names, ledger, draft, ...)
    table.set("exact", exact::command::runner(exact::command::Environment{config, invert::draft_model::inverse_model_named}));
    table.set(exact::emu::dos_run::command());   // (CodeBreaker's own DOS executive)

    // analyze <module> ...: the analyses of a module and the facts they file
    {   // observe's runs go out to worker processes when this program hosts them
        std::optional<jobs::WorkerLauncher> workers;
        if (engine::hosting_workers()) workers = jobs::WorkerLauncher::for_this_program();
        table.set(app::analyze_command::command(app::analyze_command::Environment{config, corpus, std::move(workers)}));
    }

    // decompile, build, place: the pipeline commands that are native now (module, scoreboard, measure, teeth, sweep wait for the
    // lane kit's worker processes and its other lanes; match, repair, score16 for their native compile/compare path)
    for (cli::Command& c : engine::pipeline::commands(engine::pipeline::Environment{config, corpus}))
        table.set(std::move(c));

    // crypto <tool> ...: the Xbox 360 crypto and flash tools (keys from the xbox360_* settings)
    lazy_command(table, "crypto", [&config] {
        formats::xbox::crypto::Environment crypto_env;
        if (const auto keys = config.path("xbox360_keys")) crypto_env.keys = formats::xbox::crypto::keystore::KeyStore(*keys);
        if (const auto bin = config.path("xbox360_crypto_bin")) crypto_env.bin_dir = *bin;
        if (const auto sdk = config.path("xbox360_sdk")) crypto_env.sdk_bin_dir = *sdk / "bin" / "win32";
        return formats::xbox::crypto::command(crypto_env);
    });
    // xbox-disc, xex-basic, xenon-config, switch-tables, corpus-executables (were the codebreaker_native extension's)
    table.set(formats::xbox::disc_command::command());
    table.set(formats::xbox::nand360::command());   // x360-nand: our own NAND tool (docs/xbox360/formats.md)
    for (cli::Command& c : recompile::xenon_tools::commands(recompile::xenon_tools::Environment{config})) table.set(std::move(c));
    table.set(recompile::sdk_import::command(recompile::command::Environment{config}));   // x360-sdk-import (docs/xbox360/runtime.md 3)
    table.set(app::corpus_executables::command(app::corpus_executables::Environment{corpus}));

    // recompile, recompile-project, xenon-recompile: Xbox 360 PowerPC code as C/C++ and the projects around it
    table.set("recompile", recompile::command::recompile_runner(recompile::command::Environment{config}));
    table.set("recompile-project", recompile::command::recompile_project_runner(recompile::command::Environment{config}));
    table.set("xenon-recompile", recompile::command::xenon_recompile_runner(recompile::command::Environment{config}));

    // classes, xdk-match: what a PowerPC program's run-time type information and the XDK's libraries name
    table.set(symbols::program_commands::classes_command(symbols::program_commands::Environment{config}));
    table.set("xdk-match", symbols::program_commands::xdk_match_runner(symbols::program_commands::Environment{config}));

    // java <tool> ..., xna ...: the Java and XNA lanes' tools
    table.set("java", java::tools::runner(java::tools::Environment{config}));
    table.set("xna", xna::command::runner(xna::command::Environment{config}));

    // mcp, serve: the MCP server and the local service the terminal UI talks to (the wire protocol the UI client speaks)
    table.set(ui::mcp_command::command(ui::mcp_command::Environment{config, corpus, {}, mcp_program()}));
    table.set(ui::serve::command(ui::serve::Environment{config, corpus, {}, mcp_program()}));
    // report: one page about a program to read or share (the triage tool's reading, as HTML)
    table.set(ui::report::command(ui::report::Environment{config, corpus, mcp_program()}));

    // invert ...: the inverse models (Microsoft C 6, MSVC 2, early C) and the module pass, with the period compilers
    lazy_runner(table, "invert", [&config, corpus] { return invert::command::runner(invert::command::production(config, corpus)); });

    // cache, tidy-state: the result cache (native and older state files) and the state folder's clean-up
    table.set(base::cache::command(base::cache::CommandEnvironment{base::cache::settings_of(config), {}}));
    table.set(base::tidy_state::command(base::tidy_state::environment_of(config)));
    table.set(app::regress::command(config));

    // update: a newer CodeBreaker
    table.set("update", app::update::command);

    // settings: the effective settings, where each comes from
    table.set(base::settings::command(base::settings::Environment{&config}));

    // xex <command> <file.xex> [args]: the xex engine's command line, in-process
    formats::xex::Tools xex_tools;
    xex_tools.unpacked_dir = config.state() / "unpacked" / "xex";
    table.set("xex", [keys = config.path("xbox360_keys").value_or(config.checkout_root() / "keys")](std::span<const std::string> args) -> int {
        flush_out();
        try {
            (void)formats::xex::use_signing_key(keys);
        } catch (const Error& e) {   // only signing needs the key
            log::warn(std::string("devkit files will not be signed: ") + e.what());
        }
        return formats::xex::run(std::vector<std::string>(args.begin(), args.end()));
    });

    // xex-imports, xex-edit, ppc-calls, system-ui: Xbox 360 modules through the xex engine; imports named from the console's ordinals
    table.set(formats::xex_imports::command({xex_tools, console_ordinal_names(config)}));
    table.set(source::xex_edit::command({xex_tools}));
    table.set(analyze::ppc_calls::command({xex_tools, console_ordinal_names(config)}));
    table.set(formats::xbox::system_ui::command({}));

    // disc, media, gfx, fonts: disc images, console media packages, graphics and font files
    table.set(build::disc_image::command());
    table.set(build::boot_image::command());   // (a Windows 1.x WIN100.BIN + WIN100.OVL made again)
    table.set(formats::media::command());
    table.set(formats::gfx::command());
    table.set(formats::fonts::command(formats::fonts::Environment{
        [corpus](std::string_view name) -> std::optional<std::filesystem::path> { return corpus->retail(name); }}));

    // build16: a Win16 module built with the period toolchain (Microsoft C 6 on the DOS executive), compared with the original
    table.set(build::period16::command(build::period16::Environment{config, corpus}));

    // names, knowledge, coverage, progress, facts, origin, driver-services: over the state folder (state_commands.hpp)
    for (const char* name : {"names", "knowledge", "coverage", "progress", "facts", "origin", "driver-services"})
        lazy_command(table, name, [name, corpus, &config] {
            for (cli::Command& c : state_commands(config, corpus))
                if (c.name == name) return std::move(c);
            throw UsageError(std::string("no command ") + name);
        });
    table.set(translate::judge_c_java::command(translate::judge_c_java::Environment{config}));
    table.set(translate::judge_cs_cpp::command(translate::translation_score::Environment{config}));
    table.set(translate::judge_py_cpp::command(translate::judge_py_cpp::Environment{config}));
    table.set(translate::conform::command(translate::conform::Environment{config}));

    // heavyiron <archive> ...: Heavy Iron Studios' .HO/.HIP archives
    table.set("heavyiron", [](std::span<const std::string> args) -> int {
        return formats::xbox::heavyiron::command(std::vector<std::string>(args.begin(), args.end()));
    });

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
