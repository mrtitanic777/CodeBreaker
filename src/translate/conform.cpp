// translate/conform.cpp -- see conform.hpp: the corpus, the run (parallel, cached), and the report.
#include "translate/conform.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <exception>
#include <format>
#include <map>
#include <mutex>
#include <set>
#include <thread>

#include <nlohmann/json.hpp>

#include "core/crypto.hpp"
#include "core/error.hpp"
#include "core/fs.hpp"
#include "core/json.hpp"
#include "core/text.hpp"
#include "translate/backends/cpp17.hpp"
#include "translate/conform_internal.hpp"
#include "translate/l2.hpp"

namespace cb::translate::conform {

namespace stdfs = std::filesystem;

// ---- verdicts ---------------------------------------------------------------------------------------------------------------------------

std::string_view word(Verdict verdict) {
    switch (verdict) {
        case Verdict::Agrees: return "agrees";
        case Verdict::Refused: return "refused";
        case Verdict::Wrong: return "wrong";
        case Verdict::NoCompile: return "no-compile";
        case Verdict::NotWired: return "not-wired";
        case Verdict::Skipped: return "skipped";
    }
    return "";
}

std::optional<Verdict> verdict_of(std::string_view text_value) {
    for (const Verdict v : {Verdict::Agrees, Verdict::Refused, Verdict::Wrong, Verdict::NoCompile, Verdict::NotWired, Verdict::Skipped})
        if (word(v) == text_value) return v;
    return std::nullopt;
}

// ---- the corpus -------------------------------------------------------------------------------------------------------------------------

namespace {

std::string cf_extension(const std::string& lang) {
    if (lang == "java") return ".java";
    if (lang == "csharp") return ".cs";
    if (lang == "c") return ".c";
    if (lang == "cpp") return ".cpp";
    if (lang == "python") return ".py";
    return "." + lang;
}

}  // namespace

stdfs::path Corpus::default_root(const config::Config& config) { return config.checkout_root() / "src" / "translate" / "testdata" / "conform"; }

Corpus Corpus::load(const stdfs::path& root) {
    Corpus corpus;
    corpus.root = root;
    const stdfs::path index = root / "index.json";
    if (!stdfs::is_regular_file(index)) throw Error("the conformance corpus has no index: " + fs::to_text(index));
    const Json doc = json::load(index);
    if (!doc.is_array()) throw Error("the conformance index is not a list: " + fs::to_text(index));
    std::set<std::string> seen;
    for (const Json& entry : doc) {
        Case c;
        c.construct = entry.value("construct", std::string());
        c.title = entry.value("title", std::string());
        c.lang = entry.value("lang", std::string());
        c.name = entry.value("name", std::string());
        c.main = entry.value("main", std::string());
        if (c.construct.empty() || c.lang.empty() || c.name.empty()) throw Error("a conformance index entry needs construct, lang and name: " + entry.dump());
        c.id = c.construct + "." + c.lang;
        if (!seen.insert(c.id).second) throw Error("the conformance index names " + c.id + " twice");
        const stdfs::path stem = root / c.lang / c.name;
        c.source = stem;
        c.source += cf_extension(c.lang);
        c.l2 = stem;
        c.l2 += ".l2.json";
        c.expected = stem;
        c.expected += ".expected.txt";
        corpus.cases.push_back(std::move(c));
    }
    return corpus;
}

std::vector<Target> targets(const registry::Registry& registry) {
    std::vector<Target> out;
    for (const registry::LanguageName& n : registry.language_names())
        if (registry.has_back_end(n.id)) out.push_back({n.id, n.name});
    return out;
}

// ---- what a run keeps once --------------------------------------------------------------------------------------------------------------

const java::apimap::Registry& Shared::java_registry() {
    std::call_once(registry_once_, [this] {
        registry_ = std::make_unique<java::apimap::Registry>(java::apimap::Registry::load(backends::cpp17::api_maps_dir()));
    });
    return *registry_;
}

const judge_c_java::ProductionHost& Shared::c_java_host() {
    std::call_once(host_once_, [this] {
        host_ = std::make_unique<judge_c_java::ProductionHost>(judge_c_java::make_host(judge_c_java::Environment{environment.config}));
    });
    return *host_;
}

stdfs::path Job::config_root() const { return shared.environment.config.checkout_root() / "config"; }

Outcome Job::compare(const dotnet::judge::Run& run) const {
    namespace dj = dotnet::judge;
    dj::Run original;
    original.ok = true;
    original.exit = 0;
    original.out = expected;
    const dj::Judgement j = dj::compare(original, run);
    switch (j.verdict) {
        case dj::Verdict::Equivalent: return {Verdict::Agrees, {}};
        case dj::Verdict::Divergent: return {Verdict::Wrong, j.detail};
        case dj::Verdict::NoCompile: return {Verdict::NoCompile, j.detail};
        case dj::Verdict::Refused: return {Verdict::Refused, j.detail};
        case dj::Verdict::NoOriginal: return {Verdict::Wrong, "no reference: " + j.detail};
    }
    return {Verdict::Wrong, j.detail};
}

// ---- the cache --------------------------------------------------------------------------------------------------------------------------

namespace {

// The sizes of every file under `dir`, hashed in the order of their paths: what changed in a folder of runtime sources, without reading them.
void cf_stamp_tree(Bytes& key, const stdfs::path& dir) {
    std::vector<std::pair<std::string, std::uintmax_t>> files;
    std::error_code ec;
    for (stdfs::recursive_directory_iterator it(dir, stdfs::directory_options::skip_permission_denied, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code e2;
        if (it->is_regular_file(e2)) files.emplace_back(fs::to_text(it->path().lexically_relative(dir)), it->file_size(e2));
    }
    std::sort(files.begin(), files.end());
    for (const auto& [path, size] : files) {
        const std::string line = path + ":" + std::to_string(size) + "\n";
        key.insert(key.end(), line.begin(), line.end());
    }
}

// What a result depends on besides the program: this program's own build (the back ends are in it) and the runtime folders the back ends read.
std::string cf_stamp(const config::Config& config) {
    Bytes key;
    const stdfs::path self = fs::executable_path();
    std::error_code ec;
    const std::string identity = std::format("{}:{}:{}\n", fs::to_text(self.filename()), stdfs::file_size(self, ec),
                                             static_cast<long long>(stdfs::last_write_time(self, ec).time_since_epoch().count()));
    key.insert(key.end(), identity.begin(), identity.end());
    cf_stamp_tree(key, config.checkout_root() / "config" / "translate");
    cf_stamp_tree(key, config.checkout_root() / "config" / "java" / "api_maps");
    return crypto::to_hex(crypto::sha1(key));
}

std::string cf_key(const std::string& stamp, const std::string& target, const Case& c, const std::string& l2_text, const std::string& expected) {
    Bytes key;
    const std::string head = "conform-1\n" + stamp + "\n" + target + "\n" + c.id + "\n";
    key.insert(key.end(), head.begin(), head.end());
    key.insert(key.end(), l2_text.begin(), l2_text.end());
    key.push_back(0);
    key.insert(key.end(), expected.begin(), expected.end());
    return crypto::to_hex(crypto::sha1(key));
}

std::optional<Outcome> cf_cached(const stdfs::path& file) {
    std::error_code ec;
    if (!stdfs::is_regular_file(file, ec)) return std::nullopt;
    Json doc;
    if (!json::try_parse(fs::read_text(file), doc) || !doc.is_object()) return std::nullopt;
    const auto verdict = verdict_of(doc.value("verdict", std::string()));
    if (!verdict) return std::nullopt;
    return Outcome{*verdict, doc.value("detail", std::string())};
}

void cf_store(const stdfs::path& file, const Outcome& o) {
    Json doc = Json::object();
    doc["verdict"] = std::string(word(o.verdict));
    doc["detail"] = o.detail;
    fs::make_dirs(file.parent_path());
    fs::write_text(file, json::dump(doc, json::Style::Compact));
}

// ---- one program through one back end ---------------------------------------------------------------------------------------------------------

const registry::RuleSet* cf_rule(const registry::Registry& registry, const std::string& target, const std::string& lang, std::string& emitter) {
    for (const registry::BackEnd& b : registry.back_ends()) {
        if (b.language != target) continue;
        for (const registry::RuleSet& r : b.rules) {
            if (r.from == lang) {
                emitter = b.emitter;
                return &r;
            }
        }
    }
    return nullptr;
}

const Adapter* cf_adapter(const std::string& target, const std::string& lang) {
    for (const Adapter& a : adapters())
        if (a.target == target && a.from == lang) return &a;
    return nullptr;
}

std::string cf_clip(std::string_view s, std::size_t n) {
    std::string out(s.substr(0, n));
    for (char& c : out)
        if (c == '\n' || c == '\r' || c == '\t') c = ' ';
    return out;
}

Outcome cf_load_and_run(Shared& shared, const Case& c, const Adapter& adapter, const std::string& l2_text, const std::string& expected, const stdfs::path& work) {
    fs::remove_tree(work);
    fs::make_dirs(work);
    Job job(shared, c, expected, work);
    try {
        const Json docs = json::parse(l2_text);
        if (!docs.is_array()) return {Verdict::Refused, "the frozen L2 is not a list of units"};
        for (const Json& d : docs) {
            ir::Node* unit = l2::from_json(job.arena, d);
            if (auto* u = ir::get<ir::Unit>(unit); u != nullptr && !u->lang) u->lang = c.lang;
            job.units.push_back(unit);
        }
    } catch (const std::exception& e) {
        return {Verdict::Refused, std::string("the frozen L2 does not load: ") + e.what()};
    }
    // a program the front end could not read whole (it left an unsupported node) measures no back end: said once, for every back end
    std::vector<std::string> unread;
    for (ir::Node* unit : job.units)
        for (ir::Node* n : ir::unsupported(unit))
            if (unread.size() < 3) unread.push_back(ir::get<ir::Unsupported>(n)->raw.value_or("a construct the front end does not read"));
    if (!unread.empty()) return {Verdict::Refused, "front end: " + text::join(unread, "; ")};
    try {
        return adapter.run(job);
    } catch (const std::exception& e) {
        // a back end that throws rather than declines is a gap too, said as what it threw
        return {Verdict::Refused, std::string("error: ") + e.what()};
    }
}

Result cf_evaluate(Shared& shared, const registry::Registry& registry, const Case& c, const Target& target, const Options& options, const std::string& stamp,
                   const stdfs::path& work_root) {
    const auto started = std::chrono::steady_clock::now();
    Result r;
    r.case_id = c.id;
    r.construct = c.construct;
    r.lang = c.lang;
    r.target = target.id;
    const auto finish = [&](Verdict v, std::string detail) {
        r.verdict = v;
        r.detail = std::move(detail);
        r.seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
        return r;
    };
    std::string emitter;
    const registry::RuleSet* rule = cf_rule(registry, target.id, c.lang, emitter);
    if (rule == nullptr) return finish(Verdict::NotWired, std::format("{} has no rule set for {} yet", target.name, c.lang));
    const Adapter* adapter = cf_adapter(target.id, c.lang);
    if (adapter == nullptr)
        return finish(Verdict::NotWired, std::format("{} writes {} through {}, judged by {}, not from L2 programs yet", target.name, c.lang, emitter, rule->judge));
    for (const std::string& need : adapter->needs)
        if (const std::string missing = missing_tool(need); !missing.empty()) return finish(Verdict::Skipped, "needs " + missing + ", which is not on this computer");

    std::string l2_text, expected;
    try {
        l2_text = fs::read_text(c.l2);
        expected = fs::read_text(c.expected);
    } catch (const std::exception& e) {
        return finish(Verdict::Skipped, std::string("the program is not frozen: ") + e.what() + " (translate conform --freeze)");
    }
    const stdfs::path cache_file = shared.environment.config.state() / "translate" / "conform" / (cf_key(stamp, target.id, c, l2_text, expected) + ".json");
    if (!options.refresh) {
        if (const auto hit = cf_cached(cache_file)) {
            r.cached = true;
            return finish(hit->verdict, hit->detail);
        }
    }
    const stdfs::path work = work_root / c.id / target.id;
    const Outcome o = cf_load_and_run(shared, c, *adapter, l2_text, expected, work);
    if (!options.keep) {
        fs::remove_tree(work);
        std::error_code ec;
        stdfs::remove(work.parent_path(), ec);   // the program's folder, once the last back end has taken its own away
    }
    cf_store(cache_file, o);
    return finish(o.verdict, o.detail);
}

bool cf_wanted(const std::vector<std::string>& names, const std::string& name) { return names.empty() || std::find(names.begin(), names.end(), name) != names.end(); }

}  // namespace

std::vector<Result> run(const Environment& environment, const Corpus& corpus, const registry::Registry& registry, const Options& options) {
    std::vector<Target> wanted;
    for (const Target& t : targets(registry))
        if (cf_wanted(options.backends, t.id)) wanted.push_back(t);
    std::vector<const Case*> cases;
    for (const Case& c : corpus.cases)
        if (cf_wanted(options.constructs, c.construct) && cf_wanted(options.langs, c.lang)) cases.push_back(&c);

    Shared shared(environment);
    const std::string stamp = cf_stamp(environment.config);
    const stdfs::path work_root = options.work.empty() ? environment.config.checkout_root() / "work" / "conform-run" : options.work;
    std::vector<std::pair<std::size_t, std::size_t>> jobs;   // (case, target) in the order of the results
    for (std::size_t i = 0; i < cases.size(); i++)
        for (std::size_t t = 0; t < wanted.size(); t++) jobs.emplace_back(i, t);

    std::vector<Result> results(jobs.size());
    std::atomic<std::size_t> next{0};
    std::mutex report_lock;
    const auto worker = [&] {
        for (;;) {
            const std::size_t k = next.fetch_add(1);
            if (k >= jobs.size()) return;
            results[k] = cf_evaluate(shared, registry, *cases[jobs[k].first], wanted[jobs[k].second], options, stamp, work_root);
            if (options.progress) {
                std::lock_guard<std::mutex> guard(report_lock);
                options.progress(results[k]);
            }
        }
    };
    const unsigned n = std::clamp<unsigned>(options.jobs, 1u, 8u);
    std::vector<std::thread> pool;
    for (unsigned k = 0; k < std::min<std::size_t>(n, std::max<std::size_t>(jobs.size(), 1)); k++) pool.emplace_back(worker);
    for (std::thread& t : pool) t.join();
    if (!options.keep) {
        std::error_code ec;
        stdfs::remove(work_root, ec);   // (the folder itself, when nothing is left in it)
    }
    return results;
}

// ---- the report -------------------------------------------------------------------------------------------------------------------------

namespace {

std::string cf_cell(Verdict v) {
    switch (v) {
        case Verdict::Agrees: return "agrees";
        case Verdict::Refused: return "refused";
        case Verdict::Wrong: return "**WRONG**";
        case Verdict::NoCompile: return "**NO-COMPILE**";
        case Verdict::NotWired: return "-";
        case Verdict::Skipped: return "skip";
    }
    return "";
}

}  // namespace

std::string matrix(const std::vector<Result>& results, const std::vector<Target>& columns) {
    std::string out = "| program |";
    for (const Target& t : columns) out += " " + t.name + " |";
    out += "\n|---|";
    for (std::size_t i = 0; i < columns.size(); i++) out += "---|";
    out += "\n";
    std::vector<std::string> order;
    std::map<std::string, std::map<std::string, Verdict>> by_case;
    for (const Result& r : results) {
        if (!by_case.contains(r.case_id)) order.push_back(r.case_id);
        by_case[r.case_id][r.target] = r.verdict;
    }
    for (const std::string& id : order) {
        out += "| " + id + " |";
        for (const Target& t : columns) {
            const auto& row = by_case[id];
            const auto it = row.find(t.id);
            out += " " + (it == row.end() ? std::string() : cf_cell(it->second)) + " |";
        }
        out += "\n";
    }
    return out;
}

std::string summary(const std::vector<Result>& results, const std::vector<Target>& columns) {
    std::string out = "| back end | agrees | refused | wrong | no-compile | not wired | skipped | agree / refused / wrong |\n|---|---|---|---|---|---|---|---|\n";
    for (const Target& t : columns) {
        std::size_t count[6] = {0, 0, 0, 0, 0, 0};
        for (const Result& r : results)
            if (r.target == t.id) count[static_cast<std::size_t>(r.verdict)]++;
        out += std::format("| {} | {} | {} | {} | {} | {} | {} | {} / {} / {} |\n", t.name, count[0], count[1], count[2], count[3], count[4], count[5], count[0], count[1], count[2]);
    }
    return out;
}

std::string details(const std::vector<Result>& results) {
    std::string out;
    for (const Result& r : results) {
        if (r.verdict == Verdict::Agrees || r.verdict == Verdict::NotWired) continue;
        out += std::format("- {} -> {}: {}{}{}\n", r.case_id, r.target, word(r.verdict), r.detail.empty() ? "" : " -- ", cf_clip(r.detail, 600));
    }
    return out;
}

}  // namespace cb::translate::conform
