#include "engine/pipeline.hpp"

#include <algorithm>
#include <format>
#include <set>

#include "build/module.hpp"
#include "core/error.hpp"
#include "core/fs.hpp"
#include "core/log.hpp"
#include "core/sys.hpp"
#include "decompile/decompiler.hpp"
#include "formats/dos.hpp"
#include "jobs/workers.hpp"
#include "engine/decompile_many.hpp"
#include "engine/judge_program.hpp"
#include "engine/pipeline_world.hpp"
#include "source/placement.hpp"
#include "store/judge_seat.hpp"
#include "verify/measure.hpp"
#include "verify/sweep.hpp"

namespace cb::engine::pipeline {

namespace stdfs = std::filesystem;

World::World(const Environment& environment) : config_(environment.config), store_folder_(environment.store), kit_(environment.config, environment.corpus) {
    workers_ = environment.workers || engine::hosting_workers();
    if (workers_) kit_.set_worker_launcher(jobs::WorkerLauncher::for_this_program());
}

World::~World() = default;

store::FunctionStore& World::store() {
    if (!store_) {
        const stdfs::path folder = store_folder_.empty() ? config_.state() : store_folder_;
        store_ = std::make_unique<store::FunctionStore>(folder / "functions.sqlite", folder / "db");
    }
    return *store_;
}

const verify::reconstruct::Kinds& World::kinds() {
    if (!kinds_) {
        kinds_.emplace();
        kit_.add_lanes(*kinds_);
    }
    return *kinds_;
}

const verify::reconstruct::Reconstructor& World::reconstructor() {
    if (!reconstructor_) {
        verify::reconstruct::Services services = kit_.reconstruct_services(kinds(), store());
        if (!store::in_judge_seat())
            services.judge_program = [this](const stdfs::path& module, const verify::reconstruct::Made& made, const verify::reconstruct::Services& asked) {
                return judge_in_program(config_, module, made, asked, workers_);
            };
        if (verbose) services.log = [](std::string_view line) { cb::out("{}\n", line); };
        reconstructor_ = std::make_unique<verify::reconstruct::Reconstructor>(std::move(services));
    }
    return *reconstructor_;
}

store::converted::Store World::converted() const {
    return store::converted::Store(config_.converted_root());
}

std::optional<stdfs::path> World::find(std::string_view module) {
    std::error_code ec;
    const stdfs::path as_given = fs::from_text(module);
    if (stdfs::is_directory(as_given, ec)) return as_given;   // a folder: a Java program
    return corpus().retail(module);
}

// ---- decompile <module|folder>... [--out FILE|FOLDER] ---------------------------------------------------------------------------------------

namespace {

// More than one program, or a folder: decompile_many. Nullopt for one program, which decompile::decompiler::command does.
std::optional<int> decompile_several(World& world, const std::vector<std::string>& words) {
    std::vector<std::string> modules;
    std::optional<stdfs::path> out;
    decompile_many::Options options;
    bool folder = false;
    std::vector<stdfs::path> programs;
    for (std::size_t i = 0; i < words.size(); ++i) {
        const std::string& word = words[i];
        if (word == "--help" || word == "-h") return std::nullopt;
        if (word == "--out" || word == "-o") {
            if (i + 1 == words.size()) throw UsageError(word + " needs a folder");
            out = fs::from_text(words[++i]);
        } else if (word == "--by-class") {
            options.by_class = true;
        } else {
            modules.push_back(word);
            std::error_code ec;
            folder = folder || stdfs::is_directory(fs::from_text(word), ec);
        }
    }
    if (!folder && modules.size() < 2) return std::nullopt;
    for (const std::string& module : modules) {
        if (module.starts_with("--")) throw UsageError("decompile does not know '" + module + "' (codebreaker decompile --help)");
        std::error_code ec;
        if (const stdfs::path as_given = fs::from_text(module); stdfs::is_directory(as_given, ec)) {
            const std::vector<stdfs::path> found = decompile_many::programs_in(as_given);
            programs.insert(programs.end(), found.begin(), found.end());
        } else if (const std::optional<stdfs::path> path = world.corpus().retail(module)) {
            programs.push_back(*path);
        } else {
            throw UsageError("no module '" + module + "'");
        }
    }
    std::set<stdfs::path> seen;
    std::erase_if(programs, [&](const stdfs::path& p) { return !seen.insert(p).second; });
    if (programs.empty()) throw UsageError("no program to decompile there");
    const std::vector<decompile_many::Item> items = decompile_many::placed(programs, out);
    options.new_modules = decompile_many::new_among(items, [&](const stdfs::path& p) { return world.corpus().sha(p); },
                                                    [&](const std::string& hash) { return !world.kit().knowledge().store().bodies(hash).empty(); });
    const decompile_many::Summary made = decompile_many::run(world.config(), jobs::WorkerLauncher::for_this_program(), items, options,
                                                             [](std::string_view line) { cb::out("{}\n", line); });
    cb::out("{} of {} programs decompiled{}\n", made.done, programs.size(), made.copies ? std::format(" ({} the same file as another)", made.copies) : std::string());
    return made.failed ? 1 : 0;
}

}  // namespace

cli::Command decompile(const Environment& environment) {
    cli::Command declared{"decompile",
                          "decompile any module the corpus or a path names, and write its functions as C",
                          {cli::Positional{"args", "<module|folder>... [--out FILE|FOLDER]", false, true}},
                          {}, {}, "Reconstruct", "Nothing is built or judged; `module` does that."};
    declared.passthrough = true;
    return in_world(std::move(declared), environment, [](World& world, const cli::Args& args) {
        const std::vector<std::string> words = args.values("args");
        if (const std::optional<int> code = decompile_several(world, words)) return *code;
        return decompile::decompiler::command(world.kit().decompiler(), world.corpus(), world.converted(), words);
    });
}

// ---- place <module>... | --all [--list] ---------------------------------------------------------------------------------------

cli::Command place(const Environment& environment) {
    cli::Command declared{"place", "say where each module's source goes in the source tree, and how that was decided",
                          {cli::Positional{"args", "<module>... | --all [--list]", false, true}},
                          {}, {}, "Reconstruct", "Writes nothing but the report."};
    declared.passthrough = true;
    return in_world(std::move(declared), environment, [](World& world, const cli::Args& args) {
        base::Corpus& corpus = world.corpus();
        const stdfs::path table_file = world.config().checkout_root() / "config" / "source" / "placement.json";
        const source::placement::Placement where(corpus.design_dir().parent_path(), source::placement::load_table(table_file, corpus.current()));
        const std::vector<std::string> words = args.values("args");
        return source::placement::place_command(where, corpus, words);
    });
}

// ---- judging one program (measure, and Convert's judging stage) ------------------------------------------------------------------

namespace {

// The lane that judges `program`, the reconstructor's run over it, and each function's candidate as the store now has it.
Judging judge_in(World& world, const stdfs::path& program, const JudgeSteps& steps) {
    Judging out;
    const verify::reconstruct::Reconstructor& reconstructor = world.reconstructor();
    const std::optional<std::string> kind = reconstructor.services().kind_of_file(program);
    if (!kind) {
        out.why_not = "CodeBreaker has no judge for this kind of program yet.";
        return out;
    }
    out.lane = *kind;
    if (world.kinds().find(*kind) == nullptr) {
        out.why_not = std::format("The tools of the {} judge are not set up on this computer (Settings, Advanced).", *kind);
        if (*kind == "win64" && !sys::kWindows) out.why_not += " Your system's packages clang and lld are all this one needs.";
        return out;
    }
    if (!steps.progress && !steps.stop) {
        out.outcome = reconstructor.run(program);
    } else {   // (a reconstructor for this run, over the same lanes and store, told the steps)
        verify::reconstruct::Services services = reconstructor.services();
        services.progress = steps.progress;
        services.stop = steps.stop;
        out.outcome = verify::reconstruct::Reconstructor(std::move(services)).run(program);
    }
    for (const store::Candidate& c : world.store().candidates(out.outcome.sha, out.outcome.profile)) {
        JudgedFunction f;
        f.key = c.addr;
        f.name = c.name.value_or(std::string());
        if (c.verdict) f.verdict = store::parse_verdict(*c.verdict);
        f.classification = c.classification();
        f.reason = c.reason;
        f.detail = c.detail;
        out.functions.push_back(std::move(f));
    }
    out.judged = true;
    return out;
}

}  // namespace

Judging judge(const Environment& environment, const stdfs::path& program, const JudgeSteps& steps) {
    World world(environment);
    return judge_in(world, program, steps);
}

// ---- measure <module> ---------------------------------------------------------------------------------------------------------

cli::Command measure(const Environment& environment) {
    cli::Command declared = verify::measure::command(verify::measure::Services{});
    declared.area = "Reconstruct";
    return in_world(std::move(declared), environment, [](World& world, const cli::Args& args) {
        world.verbose = true;
        verify::measure::Services services;
        services.find_module = [&world](std::string_view module) { return world.find(module); };
        // The engine is the only way there is: --no-engine and --engine are read and make no difference.
        services.judge = [&world](const stdfs::path& module, verify::measure::Engine) {
            const Judging done = judge_in(world, module, {});
            if (!done.judged) throw UsageError(done.why_not);
            std::vector<verify::measure::Row> rows;
            for (const JudgedFunction& f : done.functions) rows.push_back({.verdict = f.verdict, .reason = f.reason, .detail = f.detail, .name = f.name.empty() ? f.key : f.name, .limits = f.classification.reasons});
            return rows;
        };
        return verify::measure::command(std::move(services)).handler(args);
    });
}

// ---- sweep [--16 | --drivers | --dos | --all] [--only LIST] [--status] [--again] -------------------------------------------------

namespace {

// The real-mode programs of the corpus, smallest first: one per name, the best copy, of a name with a DOS extension that reads as a program.
std::vector<stdfs::path> dos_programs_of(base::Corpus& corpus) {
    static constexpr std::string_view kExtensions[] = {".exe", ".com", ".sys", ".dos", ".mod", ".new", ".vxd", ".386", ".bin", ".ovl"};
    const auto index = corpus.index();
    std::vector<std::string> names;
    for (const auto& [name, copies] : *index) {
        (void)copies;
        if (std::any_of(std::begin(kExtensions), std::end(kExtensions), [&](std::string_view e) { return name.ends_with(e); })) names.push_back(name);
    }
    std::sort(names.begin(), names.end());
    std::vector<std::pair<std::uintmax_t, stdfs::path>> found;
    for (const std::string& name : names) {
        const stdfs::path& best = index->at(name).front();
        try {
            const Bytes data = fs::read_file(best);
            if (formats::dos::kind_of(data, name)) {
                std::error_code ec;
                found.emplace_back(stdfs::file_size(best, ec), best);
            }
        } catch (const Error&) {   // a file that cannot be read is not a program
        }
    }
    std::stable_sort(found.begin(), found.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    std::vector<stdfs::path> paths;
    for (auto& entry : found) paths.push_back(std::move(entry.second));
    return paths;
}

}  // namespace

cli::Command sweep(const Environment& environment) {
    cli::Command declared{"sweep", "reconstruct and judge every module of the corpus, smallest first, resumably", verify::sweep::params(), {}, {}, "Reconstruct",
                          "A module counts as measured when every one of its functions has a result under the current verifier settings."};
    return in_world(std::move(declared), environment, [environment](World& world, const cli::Args& args) {
        const verify::sweep::Options options = verify::sweep::options_of(args);
        verify::sweep::Services services{.reconstruct = world.reconstructor(), .store = world.store(),
                                         .modules = [&world](std::string_view kind) -> std::vector<stdfs::path> {
                                             base::Corpus& corpus = world.corpus();
                                             if (kind == "le") return corpus.modules(base::Lane::Le, base::le_module_extensions());
                                             if (kind == "dos") return dos_programs_of(corpus);
                                             if (const auto lane = base::lane_from_name(kind)) return corpus.modules(*lane);
                                             return {};
                                         }};
        services.tools_missing = [&world]() -> std::optional<std::string> {
            if (toolchain::watcom::OpenWatcom::from_settings(world.config().text("openwatcom")).tool("wcc386").empty())
                return "OpenWatcom is not set up (settings.json: openwatcom): nothing could be built";
            return std::nullopt;
        };
        services.out = [](std::string_view line) { cb::out("{}\n", line); };
        services.err = [](std::string_view line) { cb::err("{}\n", line); };
        return verify::sweep::run(options, services);
    });
}

// ---- build <module>... [--out DIR] [--no-run] -------------------------------------------------------------------------------------

cli::Command build(const Environment& environment) {
    build::module::ModuleBuilder declaring{build::module::Services{}};
    cli::Command declared = declaring.command();
    declared.area = "Reconstruct";
    return in_world(std::move(declared), environment, [](World& world, const cli::Args& args) {
        const build::module::ModuleBuilder builder(world.kit().module_services());
        return builder.command().handler(args);
    });
}

std::vector<cli::Command> commands(const Environment& environment) {
    return {decompile(environment), module(environment), scoreboard(environment), build(environment), measure(environment), teeth(environment),
            sweep(environment),     match(environment),  score16(environment),    repair(environment), place(environment)};
}

}  // namespace cb::engine::pipeline
