// java/tools.cpp -- see tools.hpp.
#include "java/tools.hpp"

#include <algorithm>
#include <format>
#include <memory>
#include <map>
#include <mutex>
#include <set>

#include "base/config.hpp"
#include "core/error.hpp"
#include "core/env.hpp"
#include "core/fs.hpp"
#include "core/http.hpp"
#include "core/log.hpp"
#include "core/process.hpp"
#include "core/text.hpp"
#include "core/tools.hpp"
#include "java/projects/contribution.hpp"
#include "java/analyze.hpp"
#include "java/assembly.hpp"
#include "java/console/assets.hpp"
#include "java/console/platform_config.hpp"
#include "java/console/project_layout.hpp"
#include "java/console/project_scan.hpp"
#include "java/console/sdk.hpp"
#include "java/console/vcxproj.hpp"
#include "java/console/worklist.hpp"
#include "java/console/xact.hpp"
#include "java/corpus.hpp"
#include "java/decompiler/decompiler.hpp"
#include "translate/frontends/java/frontend.hpp"
#include "java/ledger.hpp"
#include "base/java_data.hpp"
#include "java/port.hpp"
#include "formats/pe.hpp"
#include "java/probe.hpp"
#include "java/production.hpp"
#include "java/report.hpp"
#include "java/scaffold.hpp"
#include "java/signatures.hpp"
#include "java/transpile.hpp"

namespace cb::java::tools {

namespace {

namespace stdfs = std::filesystem;
namespace console = cb::java::console;

constexpr int kOk = 0, kProblem = 1, kUsage = 2, kGate = 3, kDecompile = 4;

void jt_out(std::string_view s) { cb::out("{}\n", s); }   // results go to stdout
void jt_err(std::string_view s) { cb::err("{}\n", s); }   // everything else to stderr

// A path as the platform writes it (backslashes), as the messages of the tools have it.
std::string jt_native(const stdfs::path& p) {
    stdfs::path q = p;
    return q.make_preferred().string();
}

std::string jt_abs(const stdfs::path& p) { return jt_native(stdfs::absolute(p).lexically_normal()); }

std::string jt_bool(bool b) { return b ? "True" : "False"; }

// One run of a tool: the checkout's configuration, the lane's folder, and the transpiler assembled over it the first time a tool asks for it.
class Context {
public:
    explicit Context(Environment env)
        : env_(std::move(env)), data_(env_.config.checkout_root() / "config" / "java"), projects_(projects::builtin_contribution(data_)) {}

    const cb::config::Config& config() const { return env_.config; }
    const JavaData& data() const { return data_; }
    // What the projects of this build add to the command: their source makers, their sounds, their kinds of input for `port`.
    const projects::Contribution& projects() const { return projects_; }

    // The transpiler. Its front end finds the JDK and the libraries when it runs.
    assembly::Assembly& assembly() {
        if (!assembly_) {
            assembly_ = production::make_assembly(config(), data_, libraries_);
        }
        return *assembly_;
    }
    profiles::ProfileSet& profiles() { return assembly().services().profiles; }

    console::sdk::SdkHints sdk_hints(std::string_view platform, const std::optional<std::string>& override_root) const {
        console::sdk::SdkHints hints;
        if (override_root) hints.override_root = fs::from_text(*override_root);
        if (const auto kind = console::sdk::console_of(platform)) {
            const std::string& key = console::sdk::spec_of(*kind).setting_key;
            if (!key.empty()) {
                const std::string value = config().text(key);
                if (!value.empty()) hints.configured_root = fs::from_text(value);
            }
        }
        return hints;
    }

    // The JDK: the java the decompiler finds, and javac beside it (else on PATH); the libraries the game is attributed against.
    frontend::DumpTools dump_tools() { return production::dump_tools(config(), data_, libraries_); }
    // The program's own library jars (a game workspace's), for the front end's classpath: set before the transpiler is first asked for.
    void use_libraries(std::vector<stdfs::path> libraries) { libraries_ = std::move(libraries); }

private:
    Environment env_;
    JavaData data_;
    projects::Contribution projects_;
    std::unique_ptr<assembly::Assembly> assembly_;
    std::vector<stdfs::path> libraries_;
};

using ContextP = std::shared_ptr<Context>;

std::optional<std::string> opt_value(const cli::Args& a, std::string_view name) {
    auto v = a.value(name);
    if (v && v->empty()) return std::nullopt;
    return v;
}

// The project options a tool's command line gave: each option a project added to the tool, under the name of the project option it sets.
projects::ProjectOptions project_options_of(const projects::Contribution& contribution, std::string_view tool, const cli::Args& a) {
    projects::ProjectOptions out;
    for (const run::ToolOption& o : contribution.options) {
        if (o.tool != tool || o.key.empty()) continue;
        if (const auto v = opt_value(a, o.option.name)) out[o.key] = *v;
    }
    return out;
}

// The profile a project option names (the edition), made the active one for the length of a standalone command (signatures, vcxproj); the previous
// one comes back after.
class ProfileScope {
public:
    ProfileScope(profiles::ProfileSet& set, const projects::Contribution& contribution, std::string_view tool, const cli::Args& a) : set_(set) {
        if (!contribution.profile_of) return;
        const std::optional<std::string> name = contribution.profile_of(project_options_of(contribution, tool, a));
        if (name && *name != set_.active_name()) {
            previous_ = set_.active_name();
            set_.use(*name);
            jt_out(std::format("  edition: active target profile: {}", *name));
        }
    }
    ~ProfileScope() {
        if (previous_ && set_.active_name() != *previous_) set_.use(*previous_);
    }

private:
    profiles::ProfileSet& set_;
    std::optional<std::string> previous_;
};

console::vcxproj::FilterRules rules_of(const profiles::Profile& profile) {
    if (profile.vcxproj_filters.empty()) return console::vcxproj::FilterRules();
    std::vector<console::vcxproj::FilterRule> rules;
    for (const profiles::FilterRule& r : profile.vcxproj_filters) rules.push_back({r.pattern, r.folder});
    return console::vcxproj::FilterRules(rules);
}

// ---- the tools --------------------------------------------------------------------------------------------------------------

// What the program plays, as XACT asks for it: the project's answer (nothing for a program no project knows).
console::xact::SoundDemand demand_of(const ContextP& ctx, const stdfs::path& java_dir) {
    return ctx->projects().sound_demand ? ctx->projects().sound_demand(java_dir) : console::xact::SoundDemand{};
}

int xact_tool(const ContextP& ctx, const cli::Args& a) {
    namespace xact = console::xact;
    const std::string action = a.required("action");
    const std::string first = a.required("a");
    const std::optional<std::string> second = opt_value(a, "b"), third = opt_value(a, "c");
    if (action == "dump") {
        std::error_code ec;
        if (!stdfs::is_regular_file(fs::from_text(first), ec)) {
            jt_err("ERROR: not a file: " + first);
            return kUsage;
        }
        jt_out(xact::dump(fs::from_text(first)));
        return kOk;
    }
    if (!second) {
        jt_err(std::format("ERROR: xact {} needs a second argument", action));
        return kUsage;
    }
    if (action == "build") {
        xact::BuildOptions options;
        options.autorun = a.flag("run");
        options.java_dir = fs::from_text(first);
        if (options.autorun) {
            if (const auto info = console::sdk::detect("xbox360", ctx->sdk_hints("xbox360", std::nullopt))) options.sdk_root = info->root();
        }
        options.log = [](std::string_view line) { jt_out(line); };
        const xact::BuildResult built = xact::build(demand_of(ctx, fs::from_text(first)), fs::from_text(*second), options);
        jt_out(std::format("Wrote {} ({} cues) + build_banks.bat + convert_audio.bat to {}", jt_native(built.xap), built.cues.size(), *second));
        if (!options.autorun)
            jt_out("Next: run convert_audio.bat (ffmpeg ogg->wav) then build_banks.bat (XDK XACTBLD) -- or pass --run to autorun both now.");
        return kOk;
    }
    if (action == "coverage") {
        const xact::CueCoverage cov = xact::cue_coverage(demand_of(ctx, fs::from_text(first)), xact::read_xsb(fs::from_text(*second)));
        jt_out(std::format("needed={}  authored={}  MISSING={}  unused={}", cov.needed.size(), cov.authored.size(), cov.missing.size(), cov.unused.size()));
        for (const std::string& cue : cov.missing) {
            const auto& events = cov.needed.at(cue);
            std::string some;
            for (std::size_t i = 0; i < events.size() && i < 3; ++i) some += (some.empty() ? "" : ", ") + events[i];
            jt_out(std::format("  MISSING (silent): {}  <- {}", cue, some));
        }
        return kOk;
    }
    // match: a = java_dir, b = resources_dir; optional out dir c
    const stdfs::path out = third ? fs::from_text(*third) : stdfs::path(".");
    const xact::Match m = xact::match_sources(demand_of(ctx, fs::from_text(first)), fs::from_text(*second));
    const stdfs::path bat = xact::write_ffmpeg_script(m, out, fs::from_text(*second));
    jt_out(std::format("matched={}  MISSING={}  (index keys={})", m.matched.size(), m.missing.size(), m.index_keys));
    for (const auto& [cue, events] : m.missing) {
        std::string some;
        for (std::size_t i = 0; i < events.size() && i < 3; ++i) some += (some.empty() ? "" : ", ") + events[i];
        jt_out(std::format("  no source ogg: {}  <- {}", cue, some));
    }
    jt_out(std::format("Wrote {} (ffmpeg .ogg->.wav per matched cue).", jt_native(bat)));
    return kOk;
}

int scaffold_tool(const cli::Args& a) {
    namespace sc = cb::java::scaffold;
    const sc::Language language = sc::parse_language(a.value_or("language", "c")).value_or(sc::Language::C);
    const stdfs::path out = fs::from_text(a.required("out_dir"));
    const sc::Scaffold r = sc::write(fs::from_text(a.required("java_dir")), out, language);
    jt_out(std::format("scaffold: {} {} skeleton file(s) for {} class(es) -> {}", r.written.size(), sc::label(language), r.written.size(), a.required("out_dir")));
    return kOk;
}

int scan_project_tool(const ContextP& ctx, const cli::Args& a) {
    const console::project_scan::Resolved r = console::project_scan::resolve(fs::from_text(a.required("folder")), ctx->projects().port.recogniser.scan);
    const auto show = [](std::string_view key, const std::optional<stdfs::path>& value) {
        jt_out(std::format("  {:<10} {}", key, value ? jt_native(*value) : std::string("(not found)")));
    };
    show("base", r.base);
    show("jar", r.jar);
    show("java_src", r.java_src);
    show("lang", r.lang);
    show("resources", r.resources);
    return kOk;
}

int build_tool(const ContextP& ctx, const cli::Args& a) {
    const stdfs::path msbuild = ctx->config().path("msbuild").value_or(stdfs::path{});
    std::error_code ec;
    if (msbuild.empty() || !stdfs::is_regular_file(msbuild, ec)) {
        jt_err("MSBuild is not set up (settings.json: msbuild)");
        return kUsage;
    }
    const stdfs::path log = a.value("log") && !a.value("log")->empty() ? fs::from_text(*a.value("log")) : ctx->config().state(stdfs::path("java") / "build.log");
    fs::make_dirs(log.parent_path());
    const std::vector<std::string> argv = {jt_native(msbuild), a.required("sln"), "/m", "/nologo", "/p:Configuration=" + a.value_or("config", "Release"),
                                          "/p:Platform=" + a.value_or("platform", "Xbox 360"), "/flp:LogFile=" + jt_native(log) + ";Verbosity=normal"};
    std::string line;
    for (const std::string& c : argv) line += (line.empty() ? "" : " ") + (c.find(' ') != std::string::npos ? "\"" + c + "\"" : c);
    jt_out(line);
    cb::flush_out();
    const process::ProcessResult r = process::run({.argv = argv, .out = process::Capture::Inherit, .err = process::Capture::Inherit});
    jt_out(std::format("build {} -- log: {}", r.exit_code == 0 ? "OK" : std::format("FAILED (exit {})", r.exit_code), jt_native(log)));
    jt_out("crash-class report with the build log: codebreaker java report OUT --build-log " + jt_native(log));
    return static_cast<int>(r.exit_code);
}

int project_layout_tool(const ContextP& ctx, const cli::Args& a) {
    namespace pl = console::project_layout;
    const stdfs::path root = fs::from_text(a.required("root"));
    pl::Options options;
    if (const auto name = opt_value(a, "name")) options.name = *name;
    const pl::Layout r = pl::layout(root, pl::template_path(ctx->data()), rules_of(ctx->profiles().active()), options);
    if (r.moved != 0) jt_out(std::format("Moved {} flat entr{} down into {}\\", r.moved, r.moved == 1 ? "y" : "ies", r.name));
    if (r.refreshed) jt_out(r.refreshed->summary());   // (the file list it refreshed)
    jt_out("Solution layout ready:");
    jt_out("  " + jt_native(r.sln));
    jt_out(std::format("  {}\\  ({}.vcxproj)", jt_native(r.proj_dir), r.name));
    return kOk;
}

int platform_config_tool(const ContextP& ctx, const cli::Args& a) {
    namespace pc = console::platform_config;
    const stdfs::path out_dir = fs::from_text(a.required("out_dir"));
    fs::make_dirs(out_dir);
    pc::RunOptions options;
    options.platform = a.value_or("platform", "xbox360");
    options.sdk_hints = ctx->sdk_hints(options.platform, opt_value(a, "sdk"));
    pc::ConfigUpdate& up = options.updates;
    if (const auto v = opt_value(a, "layout")) up.layout = pc::parse_layout(*v);
    if (a.flag("invert-y")) up.invert_y = true;
    if (a.flag("no-invert-y")) up.invert_y = false;
    if (const auto v = opt_value(a, "sensitivity")) {
        try {
            up.look_sensitivity = std::stod(*v);
        } catch (const std::exception&) {
            throw UsageError("--sensitivity expects a number, got '" + *v + "'");
        }
    }
    if (const auto v = opt_value(a, "keyboard")) up.keyboard = pc::parse_keyboard(*v);
    if (const auto v = opt_value(a, "storage")) up.storage = pc::parse_storage(*v);
    for (const std::string& b : a.values("bind")) {
        const std::size_t eq = b.find('=');
        if (eq == std::string::npos) continue;
        up.binds[std::string(text::trim(std::string_view(b).substr(0, eq)))] = std::string(text::trim(std::string_view(b).substr(eq + 1)));
    }
    if (a.flag("list")) {
        options.list_only = true;
        jt_out(pc::choices_md(pc::run(out_dir, options).config));
        return kOk;
    }
    pc::RunResult r;
    try {
        r = pc::run(out_dir, options);
    } catch (const console::sdk::SdkNotFoundError& e) {
        jt_err(std::format("ERROR (SDK gate): {}", e.what()));
        return kGate;
    }
    jt_out(std::format("Wrote {} file(s) to {}", r.written.size(), jt_abs(out_dir)));
    jt_out(std::format("  controller layout={} invertY={} | keyboard={} | storage={}", pc::layout_name(r.config.controller.layout), jt_bool(r.config.controller.invert_y),
                       pc::keyboard_name(r.config.keyboard), pc::storage_name(r.config.storage)));
    if (r.sdk && !r.sdk->root().empty())
        jt_out(std::format("  SDK: {} @ {} (via {})", r.sdk->name(), jt_native(r.sdk->root()), r.sdk->source_text()));
    if (!r.unverified.empty()) jt_out("  WARNING: symbols not found in the located SDK: " + text::join(r.unverified, ", "));
    jt_out("  see " + jt_native(out_dir / "PLATFORM_CHOICES.md"));
    return kOk;
}

int sdk_tool(const ContextP& ctx, const cli::Args& a) {
    const std::string platform = a.required("platform");
    const console::sdk::SdkHints hints = ctx->sdk_hints(platform, opt_value(a, "sdk"));
    jt_out(console::sdk::describe(platform, hints));
    const auto info = console::sdk::detect(platform, hints);
    if (info && !info->include_dirs().empty()) {
        std::string dirs;
        for (const stdfs::path& d : info->include_dirs()) dirs += (dirs.empty() ? "" : ", ") + jt_native(d);
        jt_out("  include dirs: " + dirs);
    }
    return info ? kOk : kProblem;
}

int assets_tool(const ContextP& ctx, const cli::Args& a) {
    namespace as = console::assets;
    const stdfs::path jar = fs::from_text(a.required("jar"));
    std::error_code ec;
    if (!stdfs::is_regular_file(jar, ec)) {
        jt_err("ERROR: not a file: " + a.required("jar"));
        return kUsage;
    }
    as::RunOptions options;
    if (const auto code = opt_value(a, "code")) options.code_dir = fs::from_text(*code);
    options.bundle_dir = ctx->data().path({"platform", "assets"});   // the console-only assets ship from the converter's bundle
    options.only_needed = a.flag("only-needed");
    options.normalize_png = !a.flag("no-rgba");
    const stdfs::path content = fs::from_text(a.required("content_dir"));
    const as::RunResult res = as::run(jar, content, options);
    jt_out(std::format("Extracted {} asset(s) -> {}", res.written.size(), jt_abs(content)));
    if (!res.console.empty()) jt_out(std::format("  + {} console-only asset(s) from the converter bundle: {}", res.console.size(), text::join(res.console, ", ")));
    if (!res.converted.empty()) {
        std::vector<std::string> first(res.converted.begin(), res.converted.begin() + static_cast<std::ptrdiff_t>(std::min<std::size_t>(6, res.converted.size())));
        jt_out(std::format("  normalized {} non-RGBA PNG(s) to RGBA (360 render fix): {}{}", res.converted.size(), text::join(first, ", "), res.converted.size() > 6 ? " ..." : ""));
    }
    if (res.coverage) {
        const as::Coverage& cov = *res.coverage;
        jt_out(std::format("  coverage: code needs {}, jar provides {}, present {}, MISSING {}, jar extras {}", cov.needed.size(), cov.supply, cov.present.size(), cov.missing.size(), cov.extra.size()));
        for (const std::string& p : cov.missing) jt_out("    MISSING (runtime NULL image): " + p);
        if (res.report) jt_out("  report: " + jt_native(*res.report));
    }
    return kOk;
}

int signatures_tool(const ContextP& ctx, const cli::Args& a) {
    const stdfs::path java_dir = fs::from_text(a.required("java_dir"));
    std::error_code ec;
    if (!stdfs::is_directory(java_dir, ec)) {
        jt_err("ERROR: not a directory: " + a.required("java_dir"));
        return kUsage;
    }
    profiles::ProfileSet& profiles = ctx->profiles();
    const ProfileScope scope(profiles, ctx->projects(), "signatures", a);
    const signatures::Codebase code = signatures::load(java_dir);
    corpus::ResolverInputs inputs;
    const types::TypeResolver resolver = corpus::build_resolver(code.classes, inputs);
    signatures::PackageRoles roles;
    for (const auto& [package, role] : profiles.active().package_roles) roles[package] = role;
    const stdfs::path out = opt_value(a, "out") ? fs::from_text(*opt_value(a, "out")) : ctx->config().state(stdfs::path("java") / "signatures.md");
    fs::make_dirs(out.parent_path());
    fs::write_text(out, signatures::render(code, resolver, roles));
    cb::out("{}", signatures::summary(code, out));
    return kOk;
}

int worklist_tool(const ContextP& ctx, const cli::Args& a) {
    const stdfs::path out_dir = fs::from_text(a.required("out_dir"));
    std::error_code ec;
    if (!stdfs::is_directory(out_dir, ec)) {
        jt_err("ERROR: not a directory: " + a.required("out_dir"));
        return kUsage;
    }
    console::worklist::Options options;
    const std::string host = ctx->config().text("host_cxx");
    options.compiler = opt_value(a, "cc").value_or(host.empty() ? "g++" : host);
    options.standard = a.value_or("std", "c++03");
    const stdfs::path path = opt_value(a, "out") ? fs::from_text(*opt_value(a, "out")) : stdfs::path("WORKLIST.md");
    jt_out(console::worklist::run(out_dir, path, options));
    return kOk;
}

int vcxproj_tool(const ContextP& ctx, const cli::Args& a) {
    profiles::ProfileSet& profiles = ctx->profiles();
    const ProfileScope scope(profiles, ctx->projects(), "vcxproj", a);
    const stdfs::path proj = opt_value(a, "proj") ? fs::from_text(*opt_value(a, "proj")) : stdfs::current_path();   // the folder the command is run in
    jt_out(console::vcxproj::run(proj, rules_of(profiles.active())).summary());
    return kOk;
}

int report_tool(const ContextP& ctx, const cli::Args& a) {
    const stdfs::path output_dir = fs::from_text(a.required("output_dir"));
    std::error_code ec;
    if (!stdfs::is_directory(output_dir, ec)) {
        jt_err("ERROR: not a directory: " + a.required("output_dir"));
        return kUsage;
    }
    ledger::Ledger ledger;
    analyze::Options options;
    if (const auto log = opt_value(a, "build-log")) options.build_log = fs::from_text(*log);
    options.root = stdfs::current_path();
    options.platform = opt_value(a, "platform");
    options.profile = &ctx->profiles().active();
    const analyze::Counts counts = analyze::analyze_all(ledger, output_dir, options);
    report::Meta meta;
    meta.output_dir = jt_abs(output_dir);
    meta.build_log = counts.build_log_path ? jt_native(*counts.build_log_path) : "(none)";
    meta.profile = opt_value(a, "profile").value_or("(unspecified)");
    const stdfs::path out_dir = report::write_reports(ledger, output_dir, opt_value(a, "out") ? std::optional<stdfs::path>(fs::from_text(*opt_value(a, "out"))) : std::nullopt, meta);
    const ledger::SeverityCounts sevs = ledger.totals_by_severity();
    jt_out("Analyzed " + jt_abs(output_dir));
    jt_out(std::format("  markers={}  rules={}  lint={}  build_log={}", counts.markers, counts.rules, counts.corrupt_strings, counts.build_log));
    jt_out(std::format("  events: {}  (HIGH={} MED={} LOW={})", ledger.size(), sevs[static_cast<std::size_t>(ledger::Severity::High)],
                       sevs[static_cast<std::size_t>(ledger::Severity::Med)], sevs[static_cast<std::size_t>(ledger::Severity::Low)]));
    std::vector<ledger::FileRisk> top;
    for (const ledger::FileRisk& r : ledger.file_risk_table())
        if (r.risk > 0) top.push_back(r);
    if (!top.empty()) {
        jt_out("  highest-risk files:");
        for (std::size_t i = 0; i < top.size() && i < 8; ++i) jt_out(std::format("    {:>4}  {}", top[i].risk, top[i].file));
    }
    jt_out("Report written to " + jt_abs(out_dir));
    jt_out("  open " + jt_native(out_dir / "index.md"));
    return kOk;
}

// `fernflower`: CodeBreaker's Fernflower (java/decompiler) over a jar, saved into a folder (decompiler::save_into_folder): an archive's entries (its
// classes as Java, its other files as they are, its directories) at their own paths under the folder, a loose class at its path; the archive's
// manifest is not written (the saver's createArchive does nothing).
int fernflower_tool(const cli::Args& a) {
    namespace jd = cb::java::decompiler;
    jd::DecompileRequest req;
    req.sources.push_back(fs::from_text(a.required("source")));
    for (const std::string& lib : a.values("lib")) req.libraries.push_back(fs::from_text(lib));
    // (any key, as BaseDecompiler's options map takes it, the long internal ones too)
    for (const std::string& option : a.values("option")) {
        const std::size_t eq = option.find('=');
        if (eq == std::string::npos || eq == 0) {
            jt_err("ERROR: --option takes KEY=VALUE, not: " + option);
            return kUsage;
        }
        req.options[option.substr(0, eq)] = option.substr(eq + 1);
    }
    req.on_log = [](const std::string& line) { jt_out(line); };
    const jd::DecompileResult res = jd::decompile(req);
    const stdfs::path out = fs::from_text(a.required("out_dir"));
    const int classes = jd::save_into_folder(res, out);
    jt_out(std::format("{} classes decompiled -> {}", classes, jt_native(out)));
    return kOk;
}

// The steps of `convert --project`: the platform config, then the Visual Studio project. Each is best effort -- a missing SDK is reported, never
// fatal to the conversion.
void project_steps(const ContextP& ctx, const stdfs::path& out_dir, const std::string& platform, const std::optional<std::string>& sdk) {
    namespace pc = console::platform_config;
    try {
        pc::RunOptions options;
        options.platform = platform;
        options.sdk_hints = ctx->sdk_hints(options.platform, sdk);
        const pc::RunResult r = pc::run(out_dir, options);
        jt_out(std::format("  project: config emitted ({} file(s), controller binds preserved)", r.written.size()));
    } catch (const console::sdk::SdkNotFoundError& e) {
        jt_out(std::format("  project: platform-config skipped (SDK gate): {}", e.what()));
    } catch (const std::exception& e) {   // config must not abort the reconvert
        jt_out(std::format("  project: platform-config FAILED: {}", e.what()));
    }
    // If out_dir already holds a .vcxproj, this is a RECONVERT -> just refresh its file list. If not (a brand-new edition/project), BOOTSTRAP the full
    // solution layout (.sln + .vcxproj from the template) so the first convert of any edition is buildable without a manual `project-layout`.
    const stdfs::path proj_abs = stdfs::absolute(out_dir).lexically_normal();
    bool has_vcxproj = false;
    std::error_code ec;
    if (stdfs::is_directory(proj_abs, ec))
        for (const auto& entry : stdfs::directory_iterator(proj_abs))
            if (entry.path().extension() == ".vcxproj") has_vcxproj = true;
    try {
        const console::vcxproj::FilterRules rules = rules_of(ctx->profiles().active());
        if (has_vcxproj) {
            jt_out(console::vcxproj::run(proj_abs, rules).summary());   // prints its own byte/file-count status
            jt_out("  project: VS project + filters refreshed");
        } else {
            // out_dir is the project subfolder (the reference layout is <root>/<Name>/<Name>.vcxproj), so the solution root is its parent and the
            // project name is its basename.
            namespace pl = console::project_layout;
            pl::Options options;
            options.name = jt_native((proj_abs.has_filename() ? proj_abs : proj_abs.parent_path()).filename());
            const pl::Layout info = pl::layout(proj_abs.parent_path(), pl::template_path(ctx->data()), rules, options);
            if (info.refreshed) jt_out(info.refreshed->summary());   // (the file list it refreshed)
            jt_out(std::format("  project: VS solution bootstrapped -> {} (+ {})", jt_native(info.sln.filename()), jt_native(info.project_file.filename())));
        }
    } catch (const std::exception& e) {   // the project step must not abort convert
        jt_out(std::format("  project: VS project step FAILED: {}", e.what()));
    }
}

int convert_tool(const ContextP& ctx, const cli::Args& a) {
    std::optional<std::string> java_arg = opt_value(a, "java_dir"), out_arg = opt_value(a, "out_dir");
    stdfs::path java_dir = java_arg ? fs::from_text(*java_arg) : stdfs::path{};
    stdfs::path out_dir = out_arg ? fs::from_text(*out_arg) : stdfs::path{};
    const projects::ProjectOptions given_options = project_options_of(ctx->projects(), "convert", a);
    // an option a project makes the source from (`--mc-version ID`): the single positional is then the output dir.
    const projects::SourceMaker* maker = ctx->projects().source ? &*ctx->projects().source : nullptr;
    if (maker && given_options.contains(maker->option)) {
        const std::string& id = given_options.at(maker->option);
        if (!out_arg) out_dir = java_dir;
        if (out_dir.empty()) {
            jt_err(std::format("ERROR: output directory required, e.g. `convert --{} {} out/`", text::replace_all(maker->option, "_", "-"), id));
            return kUsage;
        }
        const stdfs::path workspace = opt_value(a, maker->workspace_option) ? fs::from_text(*opt_value(a, maker->workspace_option)) : out_dir / "_decompiled";
        jt_out(maker->announce(id));
        try {
            java_dir = maker->make(id, workspace, [](std::string_view line) { jt_out("  " + std::string(line)); });
        } catch (const projects::SourceError& e) {
            jt_err(std::format("ERROR (decompile): {}", e.what()));
            return kDecompile;
        }
    }
    if (java_dir.empty() || out_dir.empty()) {
        jt_err("ERROR: usage: convert <java_dir> <out_dir>" + (maker ? "   (or: convert --" + text::replace_all(maker->option, "_", "-") + " <id> <out_dir>)" : std::string()));
        return kUsage;
    }
    std::error_code ec;
    if (!stdfs::is_directory(java_dir, ec)) {
        jt_err("ERROR: not a directory: " + jt_native(java_dir));
        return kUsage;
    }
    const bool project = a.flag("project");
    transpile::Options options;
    options.cpp_std = a.value_or("cpp-std", "C++03");
    options.platform = opt_value(a, "platform").value_or("");
    options.platform_refs = a.flag("platform-refs") || project;
    if (const auto sdk = opt_value(a, "sdk")) options.sdk_override = fs::from_text(*sdk);
    if (const std::string configured = ctx->config().text("xbox360_sdk"); !configured.empty()) options.sdk_configured = fs::from_text(configured);
    options.project_options = given_options;
    if (const auto overlays = ctx->config().path("java_overlays")) options.overlays_root = *overlays;
    transpile::Summary s;
    try {
        s = ctx->assembly().convert(java_dir, out_dir, options);
    } catch (const console::sdk::SdkNotFoundError& e) {
        jt_err(std::format("ERROR (SDK gate): {}", e.what()));
        return kGate;
    }
    jt_out(std::format("Converted {} -> {}", jt_abs(java_dir), jt_abs(out_dir)));
    if (project) project_steps(ctx, out_dir, opt_value(a, "platform").value_or("xbox360"), opt_value(a, "sdk"));
    jt_out(std::format("  target: {} / {} / profile {}", s.platform, s.cpp_std, s.profile.empty() ? "?" : s.profile));
    jt_out(std::format("  parsed={}  headers={}  sources={}", s.parsed, s.headers, s.sources));
    jt_out(std::format("  verify (crash-class rule findings on output): {}", s.rule_findings));
    jt_out(std::format("  ledger events={}  (HIGH={})", s.events, s.high));
    if (s.report) jt_out("  report: " + jt_native(*s.report / "index.md"));
    return kOk;
}


// `port`: the whole job from one input and one choice (java/port.hpp): find or make the Java source, convert it, then everything the platform
// needs, then build. Each step prints a "NN%  step" line the window's progress bar follows. A step the computer has no tool for (MSBuild, CMake,
// the XDK's XACTBLD) is skipped and said; a step that fails stops the run.
// A configured CMake build's SDL2, when it is a MinGW-w64 prefix's (SDL2_DIR <prefix>/lib/cmake/SDL2 with the prefix's bin holding g++ and
// mingw32-make) and the compiler CMake chose is not that g++: the prefix. nullopt otherwise (no SDL2, another SDL2, or MinGW chosen already).
std::optional<stdfs::path> port_mingw_prefix(const stdfs::path& build_dir) {
    std::error_code ec;
    const stdfs::path cache = build_dir / "CMakeCache.txt";
    if (!stdfs::is_regular_file(cache, ec)) return std::nullopt;
    std::string sdl2, cxx;
    const std::string cached = fs::read_text(cache);
    for (std::string_view line : text::split(cached, '\n')) {
        line = text::trim(line, "\r");
        if (line.starts_with("SDL2_DIR:PATH=")) sdl2 = std::string(line.substr(14));
        else if (line.starts_with("CMAKE_CXX_COMPILER:")) cxx = std::string(line.substr(line.find('=') + 1));
    }
    const std::string suffix = "/lib/cmake/SDL2";
    if (sdl2.size() <= suffix.size() || !text::lower(sdl2).ends_with(text::lower(suffix))) return std::nullopt;
    const stdfs::path prefix = fs::from_text(sdl2.substr(0, sdl2.size() - suffix.size()));
    const stdfs::path bin = prefix / "bin";
    if (!stdfs::is_regular_file(bin / "g++.exe", ec) || !stdfs::is_regular_file(bin / "mingw32-make.exe", ec)) return std::nullopt;
    if (text::lower(cxx).find("g++") != std::string::npos) return std::nullopt;
    return prefix;
}

// A 32-bit MinGW-w64 (i686) with SDL2, for a project that must be a 32-bit program (Direct3D 7 and 8 are 32-bit only): a prefix
// on PATH, else msys2's own mingw32. Its g++ says what it builds for (-dumpmachine: i686-w64-mingw32). nullopt: none here.
std::optional<stdfs::path> port_mingw32_prefix() {
    std::vector<stdfs::path> candidates;
    const std::string path = env::get("PATH").value_or("");
    for (std::string_view dir : text::split(path, ';')) {
        const stdfs::path bin = fs::from_text(std::string(text::trim(dir)));
        if (text::lower(fs::to_text(bin.filename())) == "bin") candidates.push_back(bin.parent_path());
    }
    if (const auto msys2 = cb::tools::msys2()) candidates.push_back(*msys2 / "mingw32");   // (CB_MSYS2 names one elsewhere)
    std::error_code ec;
    for (const stdfs::path& prefix : candidates) {
        const stdfs::path bin = prefix / "bin";
        if (!stdfs::is_regular_file(bin / "g++.exe", ec) || !stdfs::is_regular_file(bin / "mingw32-make.exe", ec) ||
            !stdfs::is_directory(prefix / "lib" / "cmake" / "SDL2", ec))
            continue;
        try {
            const process::ProcessResult r = process::run({.argv = {fs::to_text(bin / "g++.exe"), "-dumpmachine"}});
            if (r.ok() && text::trim(as_text(r.out)).starts_with("i686")) return prefix;
        } catch (const std::exception&) {
        }
    }
    return std::nullopt;
}

int port_tool(const ContextP& ctx, const cli::Args& a) {
    const std::optional<port::Platform> platform = port::parse_platform(a.value_or("platform", "pc"));
    if (!platform) {
        jt_err("ERROR: --platform must be pc or xbox360");
        return kUsage;
    }
    const std::optional<std::string> out_arg = opt_value(a, "out");
    port::Plan p = port::plan(fs::from_text(a.required("input")), *platform,
                                    out_arg ? std::optional<stdfs::path>(fs::from_text(*out_arg)) : std::nullopt, ctx->projects().port.recogniser);
    if (const auto converted = ctx->config().path("converted"); converted && !out_arg) {   // (the setting's folder, or the one program's: the desktop)
        p.root = *converted / p.root.filename();
        p.project = p.root / p.name;
    }
    if (!p.problem.empty()) {
        jt_err("ERROR: " + p.problem);
        return kUsage;
    }
    const std::string platform_id(port::platform_id(*platform));
    const bool xbox = *platform == port::Platform::Xbox360;
    const bool want_build = !a.flag("no-build");
    jt_out(std::format("{} -> C++ for {}", jt_native(p.input), port::platform_title(*platform)));
    jt_out(std::format("  input: {}", port::kind_title(p)));
    if (ctx->projects().port.describe) {
        for (const std::string& line : ctx->projects().port.describe(p)) jt_out(line);
    }
    ctx->use_libraries(p.libraries);
    for (std::size_t i = 0; i < p.steps.size(); ++i) jt_out(std::format("  {}. {}", i + 1, p.steps[i]));
    // Each step's share of the bar is what it takes, not an equal slice: the build is most of a run, then a decompile, then the conversion.
    // A step that reports its own progress (the build's "[ 42%]") moves the bar inside its share.
    std::vector<double> share;
    for (const std::string& s : p.steps) share.push_back(port::step_weight(s));
    double total = 0;
    for (const double w : share) total += w;
    std::size_t step = 0;
    double done_before = 0;   // the weight of the steps before the current one
    int last_percent = 0;
    const auto mark = [&](double inside) {   // the bar at `inside` (0..1) of the current step; never backwards, 100 is Done's
        const double w = step > 0 && step - 1 < share.size() ? share[step - 1] : 0;
        const int at = total > 0 ? static_cast<int>((done_before + w * std::clamp(inside, 0.0, 1.0)) * 100.0 / total) : 0;
        last_percent = std::max(last_percent, std::min(99, at));
        return last_percent;
    };
    const auto begin = [&](std::string_view what) {
        if (step > 0 && step - 1 < share.size()) done_before += share[step - 1];
        ++step;
        jt_out(std::format("{:>3}%  {}", mark(0), what));
        cb::flush_out();
    };

    // 1. the Java source
    stdfs::path java_dir = p.java_src.value_or(stdfs::path{});
    if (p.kind == port::SourceKind::SourceJar) {
        begin("Unpacking the Java source");
        java_dir = p.root / "_source";
        jt_out(std::format("  {} .java file(s) -> {}", port::extract_java_sources(p.input, java_dir), jt_native(java_dir)));
    } else if (java_dir.empty()) {
        const projects::SourceMaker* maker = ctx->projects().source ? &*ctx->projects().source : nullptr;
        if (!maker) {
            jt_err("ERROR: no project of this build makes the Java source of this input");
            return kUsage;
        }
        begin(maker->step_title(p.version));
        try {
            java_dir = maker->make(p.version, p.root / "_decompiled", [](std::string_view line) { jt_out("  " + std::string(line)); });
        } catch (const projects::SourceError& e) {
            jt_err(std::format("ERROR (decompile): {}", e.what()));
            return kDecompile;
        }
    }

    // 1b. What the program's own kind of input needs before it is converted (a repaired copy the conversion reads, the input left as it is).
    if (ctx->projects().port.repair_source) {
        java_dir = ctx->projects().port.repair_source(p, java_dir, [](std::string_view line) { jt_out(line); });
    }

    // 2. convert
    begin("Converting the Java to C++");
    transpile::Options options;
    options.platform = platform_id;
    options.platform_refs = true;
    options.graphics = a.value_or("graphics", "opengl");
    if (xbox && options.graphics != "opengl") jt_out("  (--graphics is the PC's: the Xbox 360 draws with its own Direct3D 9)");
    if (!xbox) jt_out(std::format("  graphics: {}", transpile::graphics_api_name(options.graphics)));
    if (const std::string configured = ctx->config().text("xbox360_sdk"); !configured.empty()) options.sdk_configured = fs::from_text(configured);
    if (const auto overlays = ctx->config().path("java_overlays")) options.overlays_root = *overlays;
    if (ctx->projects().source && !p.version.empty()) options.project_options[ctx->projects().source->option] = p.version;
    transpile::Summary s;
    try {
        s = ctx->assembly().convert(java_dir, p.project, options);
    } catch (const console::sdk::SdkNotFoundError& e) {
        jt_err(std::format("ERROR (SDK gate): {}", e.what()));
        return kGate;
    }
    jt_out(std::format("  {} class(es) -> {} header(s), {} source(s) in {}", s.parsed, s.headers, s.sources, jt_native(p.project)));

    // 3. the platform config and the solution (Xbox 360)
    if (xbox) {
        begin("Writing the platform config and the Visual Studio solution");
        project_steps(ctx, p.project, platform_id, std::nullopt);
    }

    // 4. Content
    if (p.jar) {
        begin("Copying the game's textures and resources into Content");
        console::assets::RunOptions as;
        as.code_dir = p.project;
        if (xbox) as.bundle_dir = ctx->data().path({"platform", "assets"});
        as.normalize_png = xbox;
        const console::assets::RunResult res = console::assets::run(*p.jar, p.project / "Content", as);
        jt_out(std::format("  {} asset(s) -> {}", res.written.size(), jt_native(p.project / "Content")));
        if (ctx->projects().port.copy_resources) ctx->projects().port.copy_resources(p, p.project, [](std::string_view line) { jt_out(line); });
    }

    int code = kOk;
    if (xbox) {
        // 5. audio
        if (p.resources) {
            begin("Making the XACT audio banks");
            try {
                console::xact::BuildOptions xo;
                xo.java_dir = java_dir;
                xo.resources_dir = p.resources;
                if (const auto info = console::sdk::detect("xbox360", ctx->sdk_hints("xbox360", std::nullopt))) {
                    xo.sdk_root = info->root();
                    xo.autorun = true;
                }
                xo.log = [](std::string_view line) { jt_out("  " + std::string(line)); };
                const console::xact::BuildResult built = console::xact::build(demand_of(ctx, java_dir), p.project / "Content" / "Audio", xo);
                jt_out(std::format("  {} cue(s) -> {}{}", built.cues.size(), jt_native(built.xap.parent_path()),
                                   xo.autorun ? "" : "  (no Xbox 360 SDK: the bank scripts are written, not run)"));
            } catch (const std::exception& e) {
                jt_out(std::format("  audio skipped: {}", e.what()));
            }
        }
        // 6. achievements
        begin("Mapping the achievements");
        try {
            if (ctx->projects().port.map_achievements) jt_out("  " + ctx->projects().port.map_achievements(p));
        } catch (const std::exception& e) {
            jt_out(std::format("  achievements skipped: {}", e.what()));
        }
        try {   // the files the steps above added join the project
            jt_out("  " + console::vcxproj::run(p.project, rules_of(ctx->profiles().active())).summary());
        } catch (const std::exception& e) {
            jt_out(std::format("  project file list not refreshed: {}", e.what()));
        }
        // 7. build
        begin("Building the solution");
        const stdfs::path msbuild = ctx->config().path("msbuild").value_or(stdfs::path{});
        std::error_code ec;
        const stdfs::path sln = p.root / (p.name + ".sln");
        if (!want_build) {
            jt_out("  skipped: --no-build");
        } else if (msbuild.empty() || !stdfs::is_regular_file(msbuild, ec)) {
            jt_out("  skipped: MSBuild is not set up (Settings: msbuild)");
        } else if (!stdfs::is_regular_file(sln, ec)) {
            jt_out("  skipped: no solution was written (" + jt_native(sln) + ")");
        } else {
            cb::flush_out();
            const process::ProcessResult r = process::run({.argv = {jt_native(msbuild), jt_native(sln), "/m", "/nologo", "/p:Configuration=Release", "/p:Platform=Xbox 360"},
                                                            .out = process::Capture::Inherit, .err = process::Capture::Inherit});
            jt_out(r.exit_code == 0 ? std::string("  built") : std::format("  the build FAILED (exit {})", r.exit_code));
            if (r.exit_code != 0) code = kProblem;
        }
    } else {
        begin("Building with CMake");
        if (!want_build) {
            jt_out("  skipped: --no-build (the CMakeLists.txt is written; build it with any CMake)");
        } else {
            cb::flush_out();
            // the build's own "[ 42%] Building CXX object ..." becomes the bar inside this step: " 71%  Building CXX object ..."
            const PcBuild b = build_pc_project(p.project, false, [&](std::string_view line) {
                if (const int pct = build_percent_of_line(line); pct >= 0) {
                    const std::size_t close = line.find(']');
                    jt_out(std::format("{:>3}%  {}", mark(pct / 100.0), text::trim(line.substr(close + 1))));
                } else {
                    jt_out(std::string(line));
                }
                cb::flush_out();
            });
            if (b.status == PcBuild::Status::NoCMake) jt_out("  skipped: CMake is not installed (the CMakeLists.txt is written; build it with any CMake)");
            else if (b.status == PcBuild::Status::Built) jt_out("  built" + (b.exe.empty() ? std::string() : ": " + jt_native(b.exe)));
            else jt_out(std::format("  the build FAILED (exit {})", b.exit_code));
            if (b.status == PcBuild::Status::Failed) code = kProblem;
        }
    }
    jt_out("100%  Done");
    jt_out("Output: " + jt_native(p.root));
    return code;
}

}  // namespace

namespace {

// The DLLs of `bin` the program needs, followed through their own imports (SDL2.dll, libstdc++-6.dll, libvorbisfile-3.dll -> libvorbis-0.dll ...),
// copied beside it so it starts outside the MinGW shell. A DLL Windows has in System32 is never copied (msys2 ships its own opengl32.dll, Mesa's
// software renderer). The names copied, in order.
std::vector<std::string> pc_copy_runtime(const stdfs::path& exe, const stdfs::path& bin, bool program32 = false) {
    std::vector<std::string> copied;
    std::set<std::string> seen;
    std::vector<stdfs::path> todo = {exe};
    std::error_code ec;
    // (a 32-bit program's system DLLs are SysWOW64's on a 64-bit Windows)
    const stdfs::path windows = fs::from_text(env::get("SystemRoot").value_or("C:\\Windows"));
    const stdfs::path system = program32 && stdfs::is_directory(windows / "SysWOW64", ec) ? windows / "SysWOW64" : windows / "System32";
    while (!todo.empty()) {
        const stdfs::path file = todo.back();
        todo.pop_back();
        std::vector<formats::pe::ImportModule> modules;
        try {
            modules = formats::pe::Image::open(file).import_table(false);
        } catch (const std::exception&) {
            continue;
        }
        for (const formats::pe::ImportModule& m : modules) {
            const std::string low = text::lower(m.module);
            if (!seen.insert(low).second) continue;
            const stdfs::path from = bin / m.module;
            if (!stdfs::is_regular_file(from, ec)) continue;
            if (stdfs::is_regular_file(system / m.module, ec)) continue;   // (a system DLL msys2 also ships, Mesa's opengl32.dll: Windows' own is used)
            stdfs::copy_file(from, exe.parent_path() / m.module, stdfs::copy_options::overwrite_existing, ec);
            if (!ec) copied.push_back(m.module);
            todo.push_back(from);
        }
    }
    return copied;
}

}  // namespace

int build_percent_of_line(std::string_view line) {
    std::size_t i = 0;
    if (line.empty() || line[0] != '[') return -1;
    ++i;
    while (i < line.size() && line[i] == ' ') ++i;
    int value = 0, digits = 0;
    while (i < line.size() && line[i] >= '0' && line[i] <= '9' && digits < 4) {
        value = value * 10 + (line[i] - '0');
        ++i;
        ++digits;
    }
    if (digits == 0 || i + 1 >= line.size() || line[i] != '%' || line[i + 1] != ']' || value > 100) return -1;
    return value;
}

namespace {

// CMake: the one the settings name (or the one found on this computer: host_tools), else whichever is on PATH.
std::string jt_cmake() {
    if (const std::optional<stdfs::path> named = config::current().path("cmake")) {
        std::error_code ec;
        if (stdfs::is_regular_file(*named, ec)) return fs::to_text(*named);
    }
    return "cmake";
}

}  // namespace

PcBuild build_pc_project(const stdfs::path& project, bool quiet, const std::function<void(std::string_view)>& on_line) {
    PcBuild out;
    try {
        if (process::run({.argv = {jt_cmake(), "--version"}}).exit_code != 0) out.status = PcBuild::Status::NoCMake;
    } catch (const std::exception&) {
        out.status = PcBuild::Status::NoCMake;
    }
    if (out.status == PcBuild::Status::NoCMake) return out;
    // Every line the tools print goes to `on_line` as it comes (the build's own "[ 42%]" is its progress); quiet: kept in <project>/build.log
    // (its errors are the result's), else printed.
    std::string log;
    struct Ran {
        std::uint32_t exit_code = 1;
    };
    const auto line_out = [&](std::string_view line) {
        if (quiet) log.append(line).append("\n");
        if (on_line) on_line(line);
        else if (!quiet) jt_out(std::string(line));
    };
    const auto run = [&](process::ProcessSpec spec) {
        spec.out = process::Capture::Collect;
        spec.err = process::Capture::Merge;
        Ran ran;
        process::Process child = process::start(spec);
        Bytes buffer(4096);
        std::string partial;
        for (;;) {
            const std::size_t n = child.read(process::Process::Stream::Out, ByteSpan(buffer.data(), buffer.size()));
            if (n == 0) break;
            for (std::size_t i = 0; i < n; ++i) {
                const char c = static_cast<char>(buffer[i]);
                if (c == '\r') continue;
                if (c != '\n') {
                    partial += c;
                    continue;
                }
                line_out(partial);
                partial.clear();
            }
        }
        if (!partial.empty()) line_out(partial);
        if (const std::optional<std::uint32_t> code = child.wait()) ran.exit_code = *code;
        return ran;
    };
    const stdfs::path build_dir = project / "build";
    std::optional<stdfs::path> mingw_bin;
    // A project that must be a 32-bit program (Direct3D 7 or 8: its CMakeLists refuses a 64-bit compiler) is built with a 32-bit
    // MinGW-w64 and its SDL2 when this computer has one, else with Visual Studio's Win32 platform.
    std::error_code lists_ec;
    const bool program32 = stdfs::is_regular_file(project / "CMakeLists.txt", lists_ec) &&
                           fs::read_text(project / "CMakeLists.txt").find("is 32-bit only") != std::string::npos;
    const std::optional<stdfs::path> mingw32 = program32 ? port_mingw32_prefix() : std::nullopt;
    Ran r;
    stdfs::path built_dir = build_dir;
    process::ProcessSpec build{.argv = {jt_cmake(), "--build", jt_native(build_dir), "--config", "Release"}};
    if (mingw32) {
        const stdfs::path bin = *mingw32 / "bin";
        mingw_bin = bin;
        line_out(std::format("a 32-bit program: building with the 32-bit MinGW-w64 ({})", jt_native(*mingw32)));
        built_dir = project / "build-mingw32";
        const std::map<std::string, std::string> env{{"PATH", jt_native(bin) + ";" + env::get("PATH").value_or("")}};
        r = run({.argv = {jt_cmake(), "-S", jt_native(project), "-B", jt_native(built_dir), "-G", "MinGW Makefiles",
                          "-DCMAKE_C_COMPILER=" + jt_native(bin / "gcc.exe"), "-DCMAKE_CXX_COMPILER=" + jt_native(bin / "g++.exe"),
                          "-DCMAKE_MAKE_PROGRAM=" + jt_native(bin / "mingw32-make.exe"), "-DCMAKE_PREFIX_PATH=" + jt_native(*mingw32),
                          "-DCMAKE_BUILD_TYPE=Release"},
                 .env = env});
        build = {.argv = {jt_cmake(), "--build", jt_native(built_dir), "--parallel"}, .env = env};
    } else if (program32) {
        line_out("a 32-bit program and no 32-bit MinGW-w64 with SDL2 here (msys2: pacman -S mingw-w64-i686-toolchain mingw-w64-i686-SDL2 "
                 "mingw-w64-i686-libvorbis): trying Visual Studio's Win32 platform");
        r = run({.argv = {jt_cmake(), "-S", jt_native(project), "-B", jt_native(build_dir), "-A", "Win32"}});
    } else {
        r = run({.argv = {jt_cmake(), "-S", jt_native(project), "-B", jt_native(build_dir)}});
    }
    // The SDL2 CMake found is MinGW's (a MinGW-w64 prefix: msys2's mingw64, ...) while the generator is another compiler's: its headers and
    // libraries are not that compiler's (MSVC stops at MinGW's winnt.h). The build is then made with that prefix's own gcc and make.
    if (r.exit_code == 0 && !program32) {   // (a 64-bit MinGW cannot build a 32-bit program)
        if (const std::optional<stdfs::path> mingw = port_mingw_prefix(build_dir)) {
            const stdfs::path bin = *mingw / "bin";
            mingw_bin = bin;
            line_out(std::format("SDL2 is MinGW's ({}): building with its compiler", jt_native(*mingw)));
            built_dir = project / "build-mingw";
            // (a cache of another generator in it, an earlier build's: CMake refuses to switch; the folder is the port's, made again)
            std::error_code ec;
            if (stdfs::is_regular_file(built_dir / "CMakeCache.txt", ec) &&
                fs::read_text(built_dir / "CMakeCache.txt").find("CMAKE_GENERATOR:INTERNAL=MinGW Makefiles") == std::string::npos) {
                stdfs::remove(built_dir / "CMakeCache.txt", ec);
                stdfs::remove_all(built_dir / "CMakeFiles", ec);
            }
            const std::map<std::string, std::string> env{{"PATH", jt_native(bin) + ";" + env::get("PATH").value_or("")}};
            r = run({.argv = {jt_cmake(), "-S", jt_native(project), "-B", jt_native(built_dir), "-G", "MinGW Makefiles",
                              "-DCMAKE_C_COMPILER=" + jt_native(bin / "gcc.exe"), "-DCMAKE_CXX_COMPILER=" + jt_native(bin / "g++.exe"),
                              "-DCMAKE_MAKE_PROGRAM=" + jt_native(bin / "mingw32-make.exe"), "-DCMAKE_BUILD_TYPE=Release"},
                     .env = env});
            build = {.argv = {jt_cmake(), "--build", jt_native(built_dir), "--parallel"}, .env = env};
        }
    }
    if (r.exit_code == 0) r = run(build);
    out.exit_code = static_cast<int>(r.exit_code);
    out.status = r.exit_code == 0 ? PcBuild::Status::Built : PcBuild::Status::Failed;
    if (out.status == PcBuild::Status::Built) {   // the program: the first .exe the build left in its folder (MSVC's under Release/)
        std::error_code ec;
        for (const stdfs::path& dir : {built_dir, built_dir / "Release"}) {
            for (stdfs::directory_iterator it(dir, ec), end; !ec && it != end && out.exe.empty(); it.increment(ec))
                if (it->is_regular_file(ec) && text::lower(fs::to_text(it->path().extension())) == ".exe") out.exe = it->path();
            ec.clear();
            if (!out.exe.empty()) break;
        }
        if (!out.exe.empty() && mingw_bin) {
            const std::vector<std::string> dlls = pc_copy_runtime(out.exe, *mingw_bin, program32);
            const std::string line = std::format("{} runtime DLL(s) copied beside {}: {}", dlls.size(), jt_native(out.exe.filename()), text::join(dlls, ", "));
            line_out(line);
        }
    }
    if (quiet) {
        out.log = project / "build.log";
        fs::write_text(out.log, log);
        // the result's lines: the compiler's first errors, else the last lines
        const std::vector<std::string_view> lines = text::split(log, '\n');
        std::string errors;
        int kept = 0;
        for (std::size_t i = 0; i < lines.size() && kept < 6; ++i)
            if (lines[i].find("error") != std::string_view::npos) {
                errors += std::string(text::trim(lines[i], " \t\r")) + "\n";
                ++kept;
            }
        if (errors.empty())
            for (std::size_t i = lines.size() > 8 ? lines.size() - 8 : 0; i < lines.size(); ++i) errors += std::string(text::trim(lines[i], " \t\r")) + "\n";
        out.tail = errors;
    }
    return out;
}

run::Tools make_tools(const Environment& environment) {
    const ContextP ctx = std::make_shared<Context>(environment);
    run::Tools tools;
    tools.project_tools = ctx->projects().tools;
    tools.project_options = ctx->projects().options;
    auto& h = tools.handlers;
    h["convert"] = [ctx](const cli::Args& a) { return convert_tool(ctx, a); };
    h["fernflower"] = [](const cli::Args& a) { return fernflower_tool(a); };
    h["scaffold"] = [](const cli::Args& a) { return scaffold_tool(a); };
    h["signatures"] = [ctx](const cli::Args& a) { return signatures_tool(ctx, a); };
    h["report"] = [ctx](const cli::Args& a) { return report_tool(ctx, a); };
    h["worklist"] = [ctx](const cli::Args& a) { return worklist_tool(ctx, a); };
    h["sdk"] = [ctx](const cli::Args& a) { return sdk_tool(ctx, a); };
    h["platform-config"] = [ctx](const cli::Args& a) { return platform_config_tool(ctx, a); };
    h["assets"] = [ctx](const cli::Args& a) { return assets_tool(ctx, a); };
    h["xact"] = [ctx](const cli::Args& a) { return xact_tool(ctx, a); };
    h["project-layout"] = [ctx](const cli::Args& a) { return project_layout_tool(ctx, a); };
    h["vcxproj"] = [ctx](const cli::Args& a) { return vcxproj_tool(ctx, a); };
    h["build"] = [ctx](const cli::Args& a) { return build_tool(ctx, a); };
    h["scan-project"] = [ctx](const cli::Args& a) { return scan_project_tool(ctx, a); };
    h["port"] = [ctx](const cli::Args& a) { return port_tool(ctx, a); };
    return tools;
}

cli::Command command(const Environment& environment) { return run::command(make_tools(environment)); }

int main(const std::vector<std::string>& args, const Environment& environment) {
    // the lane's folder (the API maps, the debug text) is the checkout's, wherever the command is run from
    const fs::ScopedEnv checkout("CB_CHECKOUT_ROOT", jt_native(environment.config.checkout_root()));
    try {
        const int code = run::main(args, make_tools(environment));
        cb::flush_out();
        return code;
    } catch (const Error& e) {   // a usage error, a file that is not there, a tool that cannot start: said, with the exit code the error carries
        cb::flush_out();
        cb::err("{}\n", e.what());
        return e.exit_code();
    }
}

std::function<int(std::span<const std::string>)> runner(const Environment& environment) {
    return [environment](std::span<const std::string> args) { return main(std::vector<std::string>(args.begin(), args.end()), environment); };
}

}  // namespace cb::java::tools
