// build/module_build.cpp -- build a module whole: prepare it, link it, run the gate, link again where the gate found a function that is not
// what the original is, check the image, run its exports; several modules side by side; the `build` command.

#include <algorithm>
#include <chrono>
#include <format>
#include <mutex>

#include "base/cache.hpp"
#include "build/module_internal.hpp"
#include "build/module_microsoft.hpp"
#include "build/own_front.hpp"
#include "build/source_form.hpp"
#include "build/working_folder.hpp"
#include "core/env.hpp"
#include "core/fs.hpp"
#include "core/log.hpp"
#include "core/parallel.hpp"
#include "core/text.hpp"
#include "formats/pe.hpp"

namespace cb::build::module {

using namespace internal;

namespace {

void say(const std::function<void(std::string_view)>& log, std::string_view line) {
    if (log) log(line);
    else cb::out("{}\n", line);
}

// The calls of the image's functions from C beside those of the original's. A comparison that fails is told, and is no reason to be without the image.
calls_compared::Compared calls_beside(const Built& b, const decompile::c_text::Module16& m16) {
    calls_compared::Compared failed;
    try {
        const std::map<std::string, core16::SegOff> places = calls_compared::places_in_map(read_text_lossy(*b.folder / "m.map"));
        std::vector<calls_compared::Function> functions;
        for (const auto& [va, name] : m16.made.by_va()) {
            const auto original = m16.where.find(static_cast<core16::Va>(va));
            const auto published = b.publics.find(name);
            const auto ours = published == b.publics.end() ? places.end() : places.find(published->second.symbol);
            if (original == m16.where.end() || ours == places.end()) continue;
            functions.push_back({name, original->second, ours->second, b.placed_c.contains(name) || b.moved_c.contains(name)});
        }
        return calls_compared::compare(formats::ne::Module::open_file(b.original), formats::ne::Module::open_file(*b.image), functions);
    } catch (const std::exception& e) {
        failed.error = e.what();
    }
    return failed;
}

}  // namespace

bool is_same_round(const BuildOptions& now, const BuildOptions& next) {
    if (now.late != next.late || now.gate != next.gate) return false;
    return !next.gated || std::ranges::all_of(*next.gated, [&](const auto& function) { return now.gated && now.gated->contains(function.first); });
}

Built ModuleBuilder::build(std::string_view module, const BuildOptions& options) const {
    const Services& s = services_;
    const std::function<void(std::string_view)>& log = options.log ? options.log : s.log;
    const std::optional<stdfs::path> found = s.retail ? s.retail(module) : std::nullopt;
    if (!found || found->empty()) throw UsageError(std::format("no module '{}' in the corpus", module));
    const stdfs::path path = *found;
    Built b(path, s.kind_of ? s.kind_of(path) : std::nullopt);
    if (!b.kind || (*b.kind != "ne" && *b.kind != "pe"))
        throw UsageError(std::format("{}: a {} module is not linked whole here", b.name, b.kind ? *b.kind : "None"));
    std::optional<OrderedMap<std::string, std::string>> gated = options.gated;
    if (gated) b.gated = *gated;
    const WorkingFolder working(s.build_folder(b.name), path, [&](std::string_view line) { say(log, line); });
    b.only_c = options.only_c;
    b.folder = working.path();   // (the working files live here; `outdir` is given the image alone)
    const stdfs::path folder = *b.folder;
    std::error_code ec;
    stdfs::create_directories(folder, ec);
    const std::shared_ptr<const Prepared> ready = [&] {
        if (options.prepared && options.prepared->win16 && options.prepared->as_written) {
            options.prepared->win16->made.update_texts(*options.prepared->as_written);
            return options.prepared;
        }
        say(log, std::format("{}: decompiling", b.name));
        auto made = std::make_shared<Prepared>(s.prepare(path, folder / "decompiled"));
        if (made->win16) made->as_written = made->win16->made.texts();
        return std::shared_ptr<const Prepared>(std::move(made));
    }();
    const Prepared& prepared = *ready;
    b.functions = prepared.functions;
    bool from_cache = false;
    const std::shared_ptr<decompile::c_text::Module16>& m16 = prepared.win16;
    const std::shared_ptr<decompile::c_text::Compilable32>& m32 = prepared.win32;
    if (*b.kind == "ne" ? !m16 : !m32) throw UsageError(std::format("{}: the module was not made ready for a build", b.name));
    if (s.checks_lack && !env::flag("CB_NO_GATE")) b.checked_without = s.checks_lack(m16 != nullptr);
    std::set<std::string> late_marks = options.late;
    if (m16) written_late(*m16, late_marks);
    if (m16 && !gated && !env::flag("CB_NO_GATE")) {
        // every C function's verdict already known (kept by the gate): the ones that differ go to assembly now, and the module is built once instead of twice
        if (auto known = gate_known(path, *m16)) {
            b.gated = *known;
            gated = std::move(known);
            from_cache = true;
        }
    }
    if (m16 && m16->description) b.disputes = disputes(*m16->description);
    say(log, std::format("{}: compiling {} functions, data and resources", b.name, m16 ? m16->made.order().size() : m32->order.size()));
    const std::optional<stdfs::path> image = m16 ? build16(b, path, *m16, folder) : build32(b, path, *m32, folder);
    // (what the build carried that the module did not have is the module's now, for whoever builds from it again)
    const auto again = [&](OrderedMap<std::string, std::string> merged, bool gate) {
        BuildOptions now = options, next = options;
        now.gated = b.gated;
        now.gate = !gated || from_cache || options.gate;
        next.late = late_marks;
        next.prepared = ready;
        next.gated = std::move(merged);
        next.gate = gate;
        if (is_same_round(now, next)) {
            std::vector<std::string> names;
            for (const auto& [name, why] : b.resident_overflow.empty() ? *next.gated : b.resident_overflow) names.push_back(name);
            b.error = "the build comes to the same round again and was ended: " + text::join(names, ", ");
            say(log, std::format("{}: {}", b.name, b.error));
            return b;
        }
        return build(module, next);
    };
    if (!b.resident_overflow.empty()) {
        say(log, std::format("{}: {} have no place in their segment as C: rebuilt from their instructions", b.name, b.resident_overflow.size()));
        // (and the gate still runs on what is left as C, if this build was to run it: the overflow is found before the gate, and a build handed its gated set runs none)
        OrderedMap<std::string, std::string> merged = b.gated;
        for (const auto& [name, why] : b.resident_overflow) merged.insert_or_assign(name, why);
        return again(std::move(merged), options.gate || !gated || from_cache);
    }
    if (!image || image->empty()) return b;
    b.image = folder / text::lower(path.filename().string());
    stdfs::copy_file(*image, *b.image, stdfs::copy_options::overwrite_existing);
    if (*b.kind == "ne") {
        whole_file_image(path, *b.image);
        if ((!gated || from_cache || options.gate) && !env::flag("CB_NO_GATE")) {
            // (built with the kept verdicts: only a C function not among them is run now)
            std::set<std::string> c_functions = b.placed_c;
            c_functions.insert(b.moved_c.begin(), b.moved_c.end());
            // (the function CB_BISECT edits is not run beside the original: it is meant to differ -- module_build16.cpp)
            if (const std::optional<std::string> bisect = env_value("CB_BISECT")) c_functions.erase(bisect->substr(0, bisect->find(':')));
            const std::vector<std::string> c(c_functions.begin(), c_functions.end());
            say(log, std::format("{}: running {} functions rebuilt from C beside the original's", b.name, c.size()));
            std::vector<std::pair<std::string, std::string>> not_run;
            OrderedMap<std::string, std::string> differ = gate(path, folder, c, *m16, &not_run, &b.checked);
            std::vector<std::pair<std::string, std::string>> failed;
            for (const auto& nw : not_run) {
                if (nw.second.starts_with("the checker failed")) failed.push_back(nw);
            }
            // (a function whose C could not be judged is not kept as C: its instructions are known to be right. MCIWAVE's 5:004A stayed C on nothing)
            if (not_run.size() > failed.size()) {
                std::vector<std::string> some;
                for (const auto& [name, why] : not_run)
                    if (some.size() < 12 && !why.starts_with("the checker failed")) some.push_back(name + " (" + why.substr(0, 80) + ")");
                say(log, std::format("{}: {} functions have no verdict: rebuilt from their instructions: {}", b.name, not_run.size() - failed.size(), text::join(some, ", ")));
                for (const auto& [name, why] : not_run)
                    if (!why.starts_with("the checker failed")) differ.insert_or_assign(name, std::string(internal::kNotJudged) + why);
            }
            if (!failed.empty()) {
                b.gate_error = std::format("{} functions ({})", failed.size(), failed[0].second.substr(0, 120));
                say(log, std::format("{}: the gate could not run {} functions: {}", b.name, failed.size(), failed[0].second.substr(0, 120)));
            }
            // (and its calls beside the original's: what each call is followed by -- the check above answers a call as the description believes; this
            // reads both as they are)
            if (s.gate_contract) {
                try {
                    for (const auto& [name, why] : s.gate_contract(path, folder, *b.image, c)) {
                        if (!differ.contains(name)) differ.insert_or_assign(name, "its calls are not the original's: " + why);
                    }
                } catch (const std::exception& e) {   // (a check that fails says so: never "all agree")
                    b.contract_error = e.what();
                    say(log, std::format("{}: the call-contract check FAILED: {}", b.name, *b.contract_error));
                }
            }
            for (const auto& [name, why] : differ) b.checked.erase(name);
            if (s.cache != nullptr) {
                std::set<std::string> all(c.begin(), c.end());
                if (gated) {
                    for (const auto& [name, why] : *gated) all.insert(name);
                }
                const std::string kept = text::join(std::vector<std::string>(all.begin(), all.end()), "\n");
                s.cache->put("gate16_set", base::cache::key({fs::read_file(path), m16->made.header()}),
                             ByteView(reinterpret_cast<const std::uint8_t*>(kept.data()), kept.size()));
            }
            const std::vector<std::string> late = load_late(*m16, differ, late_marks);
            if (!late.empty()) {   // (built and run once more, with the ones that differ for good as assembly)
                say(log, std::format("{}: {} only fault: their far pointers loaded where they are used", b.name, late.size()));
                OrderedMap<std::string, std::string> merged = gated ? *gated : OrderedMap<std::string, std::string>();
                for (const auto& [name, why] : differ) merged.insert_or_assign(name, why);
                return again(std::move(merged), true);
            }
            // (one that differed before and is C again could not be rebuilt from its instructions: building once more changes nothing. SYSDETMG was built
            // so for an hour, the same 213 each time. RECOVERY.md names them as not trusted)
            const bool progress = std::any_of(differ.begin(), differ.end(), [&](const auto& nw) { return !gated || !gated->contains(nw.first); });
            if (!differ.empty() && !progress) {
                say(log, std::format("{}: {} do not do what the original does, and could not be rebuilt from their instructions", b.name, differ.size()));
            } else if (!differ.empty()) {
                say(log, std::format("{}: {} do not do what the original does: rebuilt from their instructions", b.name, differ.size()));
                OrderedMap<std::string, std::string> merged = gated ? *gated : OrderedMap<std::string, std::string>();
                for (const auto& [name, why] : differ) merged.insert_or_assign(name, why);
                // (and the gate once more, for what is C only now: with others gone to assembly a function finds room it did not have, or compiles.
                // WINFILE's 8:0BDE came in so, never run beside the original, and called CREATETOOLBAREX with 10 of its 30 bytes. The rest is kept)
                return again(std::move(merged), s.cache != nullptr);
            }
        }
    }
    if (options.check_source && b.source_form) {   // (the image as the link wrote it: m.dll, before the whole file is made)
        source_form::SourceForm form;
        form.folder = *b.source_form;
        form.own_front = own_front::wanted();
        say(log, std::format("{}: making its source form with {}", b.name, form.own_front ? "nmake" : "wmake"));
        b.source_check = source_form::check(form, s.open_watcom, folder / "source_check", folder / "m.dll");
    }
    if (m16) b.calls = calls_beside(b, *m16);
    check(b);
    if (options.outdir) {
        stdfs::create_directories(*options.outdir, ec);
        const stdfs::path delivered = *options.outdir / b.image->filename();
        stdfs::copy_file(*b.image, delivered, stdfs::copy_options::overwrite_existing);
        b.image = delivered;
    }
    if (options.call) run(b);
    return b;
}

std::vector<std::pair<std::string, Built>> ModuleBuilder::build_many(const std::vector<std::string>& modules,
                                                                       const std::function<std::optional<stdfs::path>(const std::string&)>& outdir_of,
                                                                       bool call) const {
    const Services& s = services_;
    const auto outdir = [&](const std::string& m) { return outdir_of ? outdir_of(m) : std::nullopt; };
    const int jobs = s.workers ? s.workers() : parallel::workers();
    // (the gate and the judge run Unicorn and the tracer: builds side by side in one process would share them, so each module gets a process of its own when
    // processes can be started; else one at a time, unless CB_BUILD_THREADS asks for threads)
    const bool as_processes = static_cast<bool>(s.build_apart);
    const std::size_t procs = env::flag("CB_BUILD_THREADS") || as_processes ? std::max<std::size_t>(1, std::min<std::size_t>(static_cast<std::size_t>(jobs), modules.size())) : 1;
    std::vector<std::pair<std::string, Built>> out;
    BuildOptions options;
    options.call = call;
    // (a module whose build throws -- a file it could not write, a tool that died -- is that module's failure: its Built says so, the rest are built)
    const auto isolated = [&](const std::string& m, const std::function<Built()>& make) -> Built {
        try {
            return make();
        } catch (const std::exception& e) {
            const std::optional<stdfs::path> found = s.retail ? s.retail(m) : std::nullopt;
            Built b(found && !found->empty() ? *found : stdfs::path(m), std::nullopt);
            b.error = e.what();
            return b;
        }
    };
    if (procs == 1) {
        for (const std::string& m : modules) {
            options.outdir = outdir(m);
            out.emplace_back(m, isolated(m, [&] { return build(m, options); }));
        }
        return out;
    }
    // the largest first, so that the longest is not the one started last
    const auto size_of = [&](const std::string& m) -> std::uint64_t {
        const auto p = s.retail ? s.retail(m) : std::nullopt;
        std::error_code ec;
        return p && stdfs::is_regular_file(*p, ec) ? fs::file_size(*p) : 0;
    };
    std::vector<std::string> by_size = modules;
    std::stable_sort(by_size.begin(), by_size.end(), [&](const std::string& a, const std::string& b) { return size_of(a) > size_of(b); });
    std::mutex log_lock;
    std::size_t finished = 0;
    parallel::ThreadPool pool(procs);
    const std::vector<Built> made = parallel::parallel_map(pool, by_size, [&](const std::string& m) -> Built {
        // (a line as each module ends, with how long it took: a set of builds runs for an hour or more, and without it a long
        // build cannot be told from a stuck one)
        const auto started = std::chrono::steady_clock::now();
        Built b = isolated(m, [&]() -> Built {
        {
            std::lock_guard<std::mutex> lock(log_lock);
            say(s.log, std::format("{}: building (one of {} at once)", stdfs::path(m).filename().string(), procs));
        }
        if (as_processes) {
            if (std::optional<Built> apart = s.build_apart(m, outdir(m), call)) return std::move(*apart);
        }
        BuildOptions one;
        one.call = call;
        one.outdir = outdir(m);
        one.log = [](std::string_view) {};
        return build(m, one);
        });
        const auto took = std::chrono::duration_cast<std::chrono::seconds>(std::chrono::steady_clock::now() - started).count();
        {
            std::lock_guard<std::mutex> lock(log_lock);
            ++finished;
            say(s.log, std::format("{}: {} in {}m{:02}s ({} of {} done)", stdfs::path(m).filename().string(), b.error.empty() ? "built" : "failed",
                                   took / 60, took % 60, finished, modules.size()));
        }
        return b;
    });
    std::map<std::string, const Built*> by_name;
    for (std::size_t i = 0; i < by_size.size(); ++i) by_name[by_size[i]] = &made[i];
    for (const std::string& m : modules) out.emplace_back(m, *by_name.at(m));
    return out;
}

cli::Command ModuleBuilder::command() const {
    return cli::Command{
        "build",
        "build a whole module from its recovered source and check what came out",
        {cli::Positional{"module", "a corpus name or a file", true, true},
         cli::Option{"--out", "", "where the build goes (default: the module's project folder, build)", cli::Arg::Value, "DIR"},
         cli::Option{"--no-run", "", "do not call the built module's exports in the emulator", cli::Arg::Flag},
         cli::Option{"--check-source", "", "make the module from its source form alone and compare the image", cli::Arg::Flag},
         cli::Option{"--microsoft", "", "a 32-bit module: make it a second time with Microsoft's compiler, assembler and linker of the time, chosen by the version of LINK in the original's header, into microsoft/NAME beside the image", cli::Arg::Flag},
         cli::Option{"--diverge", "", "these functions (the build's names, comma-separated) as C whatever is kept for them, run beside the original again; each input one differs on is written whole, both sides, to diverge/NAME.txt beside the image", cli::Arg::Value, "NAMES"},
         cli::Option{"--engine", "", "accepted, as the old command line had it; the direct path is the one taken", cli::Arg::Flag},
         cli::Option{"--no-engine", "", "accepted, as the old command line had it; the direct path is the one taken", cli::Arg::Flag}},
        [this](const cli::Args& args) {
            const Services& s = services_;
            const std::vector<std::string> names = args.values("module");
            const std::optional<std::string> out = args.value("out");
            const bool call = !args.flag("no-run");
            // (--diverge: what CB_FORCE_C and CB_DIVERGE ask, for this command alone)
            std::optional<fs::ScopedEnv> force_c, diverge;
            if (const std::optional<std::string> d = args.value("diverge")) {
                const std::optional<std::string> forced = env::get("CB_FORCE_C");
                force_c.emplace("CB_FORCE_C", forced && !forced->empty() ? *forced + "," + *d : *d);
                diverge.emplace("CB_DIVERGE", *d);
            }
            std::map<std::string, std::optional<stdfs::path>> where_of;
            std::map<std::string, stdfs::path> originals;
            for (const std::string& name : names) {
                if (out) {
                    where_of[name] = fs::from_text(*out);
                    continue;
                }
                const auto path = s.retail ? s.retail(name) : std::nullopt;
                if (path && s.project_build_folder) {
                    originals[name] = *path;
                    where_of[name] = s.project_build_folder(*path);
                }
            }
            // (several: side by side, as many at once as the budget -- build_many; one: here)
            std::vector<std::pair<std::string, Built>> made;
            if (names.size() > 1 && !out) {
                made = build_many(names, [&](const std::string& m) { return where_of[m]; }, call);
            }
            int bad = 0;
            for (const std::string& name : names) {
                const auto done = std::find_if(made.begin(), made.end(), [&](const auto& nb) { return nb.first == name; });
                BuildOptions options;
                options.call = call;
                options.outdir = where_of[name];
                options.check_source = args.flag("check-source");
                const Built b = done != made.end() ? done->second : build(name, options);
                cb::out("{}\n", b.report());
                if (s.record_build && originals.contains(name)) {
                    s.record_build(originals.at(name), std::string("the whole module built from its recovered source: ") +
                                                           (b.linked() ? "linked: " + fs::to_text(*b.image) : "did not link"));
                }
                if (b.linked()) cb::out("  image      {}\n", fs::to_text(*b.image));
                bad += b.linked() ? 0 : 1;
                if (args.flag("microsoft") && b.linked()) {
                    if (b.kind != "pe") {
                        cb::out("  Microsoft   not made: only 32-bit modules are built with Microsoft's tools yet\n");
                        ++bad;
                        continue;
                    }
                    const formats::pe::OptionalHeader header = formats::pe::Image::open(b.original).optional_header();
                    const microsoft::Tools tools = microsoft::tools_for(header.linker_major, header.linker_minor, s.microsoft_compilers);
                    const stdfs::path folder = b.image->parent_path() / "microsoft" / b.name / "work";
                    const int at_once = s.workers ? s.workers() : 1;
                    s.builder->write_sources(*b.folder);   // (read from there; the build itself kept them in memory)
                    microsoft::Made second = microsoft::build(b, tools, folder, at_once);
                    if (!second.refused_c.empty() || !second.without_result.empty()) {
                        // (C OpenWatcom takes and this compiler does not: those functions as their instructions, which takes the build before it again)
                        BuildOptions again;
                        again.only_c.emplace(second.kept_c.begin(), second.kept_c.end());
                        again.call = false;
                        again.outdir = folder.parent_path() / "first";
                        const Built split = build(name, again);
                        const std::string refused = text::join(second.refused_c, ", "), without = text::join(second.without_result, ", ");
                        if (split.linked()) s.builder->write_sources(*split.folder);
                        if (split.linked()) second = microsoft::build(split, tools, folder, at_once);
                        if (!refused.empty()) second.notes.push_back("kept as instructions because this compiler does not take their C: " + refused);
                        if (!without.empty()) second.notes.push_back("kept as instructions because their C leaves out their result: " + without);
                    }
                    cb::out("{}\n", second.report(tools));
                    bad += second.image ? 0 : 1;
                }
            }
            return bad != 0 ? 1 : 0;
        },
        {},
        "Build",
        ""};
}

}  // namespace cb::build::module
