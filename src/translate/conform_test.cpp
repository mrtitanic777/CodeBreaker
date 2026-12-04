// cb-unity: alone (test helpers named for this module)
// Tests of the conformance suite: the corpus is whole and frozen, the matrix and the totals say what happened, the back ends come from the registry, a program
// takes a back end from L2 to a verdict (where the machine has the back end's toolchain), and a result is cached.
#include "translate/conform.hpp"

#include <algorithm>
#include <set>

#include <nlohmann/json.hpp>

#include "core/arena.hpp"
#include "core/fs.hpp"
#include "core/json.hpp"
#include "core/testing.hpp"
#include "translate/l2.hpp"

namespace {

namespace cf = cb::translate::conform;
namespace stdfs = std::filesystem;
using cb::Json;

cf::Environment cft_environment() { return {cb::config::Config::load(cb::testing::data_path(".."))}; }

stdfs::path cft_corpus() { return cf::Corpus::default_root(cft_environment().config); }

cf::Result cft_result(const char* id, const char* target, cf::Verdict v) {
    cf::Result r;
    r.case_id = id;
    r.target = target;
    r.verdict = v;
    return r;
}

}  // namespace

CB_TEST("translate.conform.verdict_words_round_trip", [] {
    for (const cf::Verdict v : {cf::Verdict::Agrees, cf::Verdict::Refused, cf::Verdict::Wrong, cf::Verdict::NoCompile, cf::Verdict::NotWired, cf::Verdict::Skipped}) {
        const auto back = cf::verdict_of(cf::word(v));
        CB_CHECK(back.has_value());
        CB_CHECK(*back == v);
    }
    CB_CHECK(!cf::verdict_of("maybe").has_value());
    CB_CHECK_EQ(std::string(cf::word(cf::Verdict::NoCompile)), std::string("no-compile"));
});

CB_TEST("translate.conform.the_corpus_is_whole_and_frozen", [] {
    const cf::Corpus corpus = cf::Corpus::load(cft_corpus());
    CB_CHECK(corpus.cases.size() >= 40);
    std::set<std::string> constructs, ids;
    for (const cf::Case& c : corpus.cases) {
        CB_CHECK(ids.insert(c.id).second);                      // one program for each construct and source language
        CB_CHECK(!c.title.empty());
        CB_CHECK(stdfs::is_regular_file(c.source));
        CB_CHECK(stdfs::is_regular_file(c.l2));
        CB_CHECK(stdfs::is_regular_file(c.expected));
        CB_CHECK(!cb::fs::read_text(c.expected).empty());       // every program prints something
        if (c.lang != "c" && c.lang != "python") CB_CHECK(!c.main.empty());
        constructs.insert(c.construct);
    }
    // the constructs the plan names (docs/design/languages.md, part 2)
    for (const char* want : {"inheritance", "virtual_dispatch", "interfaces", "generics", "exceptions", "closures", "variants", "pointers", "unions", "enums", "structs_by_value",
                             "integer_widths", "integer_overflow", "floating_point", "strings", "arrays_fixed", "arrays_dynamic", "arrays_multidim", "switch_fallthrough",
                             "labelled_loops", "goto", "varargs", "operator_overloading", "properties", "nested_static", "globals", "recursion", "records"})
        CB_CHECK(constructs.count(want) == 1);
});

CB_TEST("translate.conform.every_frozen_program_is_l2_of_its_language", [] {
    const cf::Corpus corpus = cf::Corpus::load(cft_corpus());
    for (const cf::Case& c : corpus.cases) {
        const Json docs = cb::json::load(c.l2);
        CB_CHECK(docs.is_array());
        CB_CHECK(!docs.empty());
        cb::Arena arena;
        for (const Json& d : docs) {
            cb::translate::ir::Node* unit = cb::translate::l2::from_json(arena, d);
            const auto* u = cb::translate::ir::get<cb::translate::ir::Unit>(unit);
            CB_CHECK(u != nullptr);
            CB_CHECK(u->lang.has_value() && *u->lang == c.lang);
        }
    }
});

CB_TEST("translate.conform.the_back_ends_come_from_the_registry", [] {
    const std::vector<cf::Target> columns = cf::targets(cb::translate::registry::standard());
    std::set<std::string> ids;
    for (const cf::Target& t : columns) ids.insert(t.id);
    for (const char* want : {"c", "cpp03", "cpp17", "csharp", "java", "go", "rust"}) CB_CHECK(ids.count(want) == 1);
    // a back end the registry knows with no adapter is a column of not-wired, not a hole in the matrix
    cb::translate::registry::Registry r;
    r.add(cb::translate::registry::FrontEnd{"python", "CPython", {".py"}});
    r.add(cb::translate::registry::BackEnd{"go", "backends/go", {{"python", "judge-py-go", "a Python program in Go", {"go"}, false}}});
    const std::vector<cf::Target> only = cf::targets(r);
    CB_CHECK_EQ(only.size(), std::size_t{1});
    CB_CHECK_EQ(only[0].id, std::string("go"));
    cf::Options options;
    options.backends = {"go"};
    options.constructs = {"inheritance"};
    options.langs = {"python"};
    options.work = cb::testing::data_path("../work/conform-tests/registry");
    const std::vector<cf::Result> results = cf::run(cft_environment(), cf::Corpus::load(cft_corpus()), r, options);
    CB_CHECK_EQ(results.size(), std::size_t{1});
    CB_CHECK(results[0].verdict == cf::Verdict::NotWired);
    CB_CHECK(results[0].detail.find("judge-py-go") != std::string::npos);   // it says what the back end is judged by instead
});

CB_TEST("translate.conform.a_back_end_with_no_rule_for_the_language_is_not_wired", [] {
    cf::Options options;
    options.backends = {"java"};   // Java is written from C programs only
    options.constructs = {"recursion"};
    options.langs = {"java"};
    options.work = cb::testing::data_path("../work/conform-tests/norule");
    const std::vector<cf::Result> results = cf::run(cft_environment(), cf::Corpus::load(cft_corpus()), cb::translate::registry::standard(), options);
    CB_CHECK_EQ(results.size(), std::size_t{1});
    CB_CHECK(results[0].verdict == cf::Verdict::NotWired);
    CB_CHECK(results[0].detail.find("no rule set") != std::string::npos);
});

CB_TEST("translate.conform.the_matrix_and_the_totals_say_what_happened", [] {
    const std::vector<cf::Target> columns = {{"c", "C"}, {"go", "Go"}};
    std::vector<cf::Result> results = {cft_result("inheritance.java", "c", cf::Verdict::Agrees), cft_result("inheritance.java", "go", cf::Verdict::Refused),
                                       cft_result("pointers.c", "c", cf::Verdict::NotWired), cft_result("pointers.c", "go", cf::Verdict::Wrong)};
    results[1].detail = "Decline: a goto";
    results[3].detail = "line 2: original \"1\", translation \"2\"";
    const std::string m = cf::matrix(results, columns);
    CB_CHECK(m.starts_with("| program | C | Go |\n|---|---|---|\n"));
    CB_CHECK(m.find("| inheritance.java | agrees | refused |\n") != std::string::npos);
    CB_CHECK(m.find("| pointers.c | - | **WRONG** |\n") != std::string::npos);
    const std::string s = cf::summary(results, columns);
    CB_CHECK(s.find("| C | 1 | 0 | 0 | 0 | 1 | 0 | 1 / 0 / 0 |\n") != std::string::npos);
    CB_CHECK(s.find("| Go | 0 | 1 | 1 | 0 | 0 | 0 | 0 / 1 / 1 |\n") != std::string::npos);
    const std::string d = cf::details(results);
    CB_CHECK(d.find("inheritance.java -> go: refused -- Decline: a goto") != std::string::npos);
    CB_CHECK(d.find("pointers.c -> go: wrong") != std::string::npos);
    CB_CHECK(d.find("agrees") == std::string::npos);        // an agreement and a missing wire are not listed
});

CB_TEST("translate.conform.the_command_is_named_and_documented", [] {
    const cb::cli::Command c = cf::command(cft_environment());
    CB_CHECK_EQ(c.name, std::string("translate"));
    CB_CHECK_EQ(c.subcommands.size(), std::size_t{1});
    CB_CHECK_EQ(c.subcommands[0].name, std::string("conform"));
    CB_CHECK(static_cast<bool>(c.subcommands[0].handler));
});

CB_TEST("translate.conform.a_program_goes_through_a_back_end_and_the_result_is_cached", [] {
    if (const std::string missing = cf::missing_tool("cxx"); !missing.empty()) throw cb::testing::Skipped("needs " + missing);
    cf::Options options;
    options.backends = {"cpp17"};
    options.constructs = {"recursion"};
    options.langs = {"java"};
    options.work = cb::testing::data_path("../work/conform-tests/run");
    options.refresh = true;
    const cf::Corpus corpus = cf::Corpus::load(cft_corpus());
    const std::vector<cf::Result> first = cf::run(cft_environment(), corpus, cb::translate::registry::standard(), options);
    CB_CHECK_EQ(first.size(), std::size_t{1});
    CB_CHECK(first[0].verdict == cf::Verdict::Agrees);   // plain recursion over ints and a few arrays: a back end that cannot do this is broken
    CB_CHECK(!first[0].cached);
    options.refresh = false;
    const std::vector<cf::Result> second = cf::run(cft_environment(), corpus, cb::translate::registry::standard(), options);
    CB_CHECK_EQ(second.size(), std::size_t{1});
    CB_CHECK(second[0].cached);
    CB_CHECK(second[0].verdict == first[0].verdict);
    CB_CHECK(!stdfs::exists(options.work / "recursion.java"));   // the per-run copies are removed
});

// The miscompiles the suite found and that were fixed at their root: they stay agreeing.
CB_TEST("translate.conform.the_fixed_miscompiles_agree", [] {
    for (const char* tool : {"dotnet", "cxx"})
        if (const std::string missing = cf::missing_tool(tool); !missing.empty()) throw cb::testing::Skipped("needs " + missing);
    const cf::Corpus corpus = cf::Corpus::load(cft_corpus());
    struct Want {
        const char* construct;
        const char* backend;
    };
    for (const Want& w : {Want{"variants", "csharp"}, Want{"integer_overflow", "cpp17"}, Want{"nested_static", "cpp17"}, Want{"exceptions", "cpp17"},
                          Want{"exceptions", "csharp"}, Want{"goto", "csharp"}, Want{"goto", "cpp17"}, Want{"integer_overflow", "csharp"}}) {
        if (std::string(w.backend).empty()) continue;
        cf::Options options;
        options.backends = {w.backend};
        options.constructs = {w.construct};
        options.langs = {"csharp"};
        options.work = cb::testing::data_path("../work/conform-tests/fixed");
        const std::vector<cf::Result> results = cf::run(cft_environment(), corpus, cb::translate::registry::standard(), options);
        CB_CHECK_EQ(results.size(), std::size_t{1});
        CB_CHECK_EQ(std::string(w.construct) + " -> " + w.backend + ": " + std::string(cf::word(results[0].verdict)) + " " + results[0].detail,
                    std::string(w.construct) + " -> " + w.backend + ": agrees ");
    }
});

CB_TEST("translate.conform.pascal_is_a_back_end_with_adapters_and_waits_for_free_pascal", [] {
    cf::Options options;
    options.backends = {"pascal"};
    options.constructs = {"inheritance"};
    options.langs = {"java"};
    options.work = cb::testing::data_path("../work/conform-tests/pascal");
    options.refresh = true;
    const cf::Corpus corpus = cf::Corpus::load(cft_corpus());
    const std::vector<cf::Result> r = cf::run(cft_environment(), corpus, cb::translate::registry::standard(), options);
    CB_CHECK_EQ(r.size(), std::size_t{1});
    if (r.size() != 1) return;
    CB_CHECK(r[0].verdict != cf::Verdict::NotWired);   // an adapter takes it
    if (!cf::missing_tool("fpc").empty()) {
        CB_CHECK(r[0].verdict == cf::Verdict::Skipped);
        CB_CHECK(r[0].detail.find("Free Pascal") != std::string::npos);
    }
});
