// translate/conform_command.cpp -- `codebreaker translate conform`: the suite from the command line.
#include <format>

#include "core/error.hpp"
#include "core/fs.hpp"
#include "core/log.hpp"
#include "verify/translate/conform.hpp"
#include "translate/registry.hpp"

namespace cb::translate::conform {

namespace {

std::string cfc_report(const std::vector<Result>& results, const std::vector<Target>& columns, const std::string& heading) {
    std::string text = "# " + heading + "\n\n## Matrix\n\n" + matrix(results, columns) + "\n## Totals\n\n" + summary(results, columns);
    const std::string why = details(results);
    if (!why.empty()) text += "\n## What is not an agreement\n\n" + why;
    return text;
}

bool cfc_wanted(const std::vector<std::string>& names, const std::string& name) { return names.empty() || std::find(names.begin(), names.end(), name) != names.end(); }

int cfc_conform(const cli::Args& args, const Environment& environment) {
    const std::filesystem::path root = args.value("corpus") ? fs::from_text(*args.value("corpus")) : Corpus::default_root(environment.config);
    const Corpus corpus = Corpus::load(root);
    const std::vector<std::string> constructs = args.values("construct"), langs = args.values("lang"), backends = args.values("backend");

    if (args.flag("list")) {
        for (const Case& c : corpus.cases)
            if (cfc_wanted(constructs, c.construct) && cfc_wanted(langs, c.lang)) cb::out("{:<28} {:<7} {}\n", c.id, c.lang, c.title);
        return 0;
    }
    if (args.flag("freeze")) {
        int failed = 0;
        for (const Case& c : corpus.cases) {
            if (!cfc_wanted(constructs, c.construct) || !cfc_wanted(langs, c.lang)) continue;
            try {
                cb::out("{:<28} {}\n", c.id, freeze(environment, corpus, c));
            } catch (const Error& e) {
                cb::out("{:<28} FAILED: {}\n", c.id, e.what());
                failed++;
            }
        }
        return failed == 0 ? 0 : 1;
    }

    Options options;
    options.backends = backends;
    options.constructs = constructs;
    options.langs = langs;
    options.keep = args.flag("keep");
    options.refresh = args.flag("refresh");
    if (const auto jobs = args.integer<unsigned>("jobs")) options.jobs = *jobs;
    if (const auto work = args.value("work")) options.work = fs::from_text(*work);
    if (args.flag("verbose"))
        options.progress = [](const Result& r) {
            cb::err("{:<28} {:<7} {}{}{}\n", r.case_id, r.target, word(r.verdict), r.cached ? " (cached)" : "", r.detail.empty() ? "" : " -- " + r.detail.substr(0, 160));
        };

    const registry::Registry& registry = registry::standard();
    std::vector<Target> columns;
    for (const Target& t : targets(registry))
        if (cfc_wanted(backends, t.id)) columns.push_back(t);
    if (columns.empty()) throw UsageError("no back end of the registry is named like that");
    const std::vector<Result> results = run(environment, corpus, registry, options);

    cb::out("{}\n{}", matrix(results, columns), summary(results, columns));
    if (args.flag("details")) cb::out("\n{}", details(results));
    if (const auto report = args.value("report")) {
        fs::write_text(fs::from_text(*report), cfc_report(results, columns, "Conformance suite"));
        cb::out("\nreport: {}\n", *report);
    }
    // a defect is a program that built and did the wrong thing, or one the target's compiler rejected: refusals and missing wires are the scoreboard's honest gaps
    for (const Result& r : results)
        if (r.verdict == Verdict::Wrong || r.verdict == Verdict::NoCompile) return 1;
    return 0;
}

}  // namespace

cli::Command command(const Environment& environment) {
    cli::Command conform;
    conform.name = "conform";
    conform.summary = "every back end measured by the same programs: emit, build, run, compare with the reference";
    conform.description =
        "Each program of the corpus (one per language construct, frozen as L2 with the output the original printed) goes through each back end of\n"
        "the registry: written, built with the target's own toolchain, run, and compared with the reference. Each pair gets one verdict: agrees,\n"
        "refused (the back end declined and said why), wrong (it ran and printed something else), no-compile, not-wired (the back end does not\n"
        "take L2 of that source language yet), or skipped (a toolchain is missing). Results are cached on what they depend on.\n"
        "The exit code is 1 when any pair is wrong or did not compile.";
    conform.params = {
        cli::Option{.name = "backend", .help = "only this back end (a language id: c, cpp17, csharp, go, java, rust ...); repeatable", .arg = cli::Arg::Value, .value_name = "ID"},
        cli::Option{.name = "construct", .help = "only this construct (inheritance, pointers ...); repeatable", .arg = cli::Arg::Value, .value_name = "NAME"},
        cli::Option{.name = "lang", .help = "only programs of this source language (java, csharp, c); repeatable", .arg = cli::Arg::Value, .value_name = "LANG"},
        cli::Option{.name = "jobs", .help = "programs in flight at once (at most 8)", .arg = cli::Arg::Value, .value_name = "N", .default_value = "8"},
        cli::Option{.name = "refresh", .help = "ignore the cache"},
        cli::Option{.name = "keep", .help = "keep the work folders"},
        cli::Option{.name = "work", .help = "the work folder (default <checkout>/work/conform-run)", .arg = cli::Arg::Value, .value_name = "DIR"},
        cli::Option{.name = "details", .help = "list every pair that is not an agreement or a missing wire, with its reason"},
        cli::Option{.name = "report", .help = "write the matrix, the totals and the details as markdown", .arg = cli::Arg::Value, .value_name = "FILE"},
        cli::Option{.name = "verbose", .help = "print each result as it comes in"},
        cli::Option{.name = "list", .help = "list the programs of the corpus and stop"},
        cli::Option{.name = "freeze", .help = "make the selected programs again from their source: the front end's L2 and the original's output"},
        cli::Option{.name = "corpus", .help = "another corpus folder (default subsystems/Language/tests/testdata/conform)", .arg = cli::Arg::Value, .value_name = "DIR"}};
    conform.handler = [environment](const cli::Args& args) { return cfc_conform(args, environment); };
    cli::Command translate;
    translate.name = "translate";
    translate.summary = "the translator's own checks (conform)";
    translate.area = "Translate";
    translate.subcommands.push_back(std::move(conform));
    return translate;
}

}  // namespace cb::translate::conform
