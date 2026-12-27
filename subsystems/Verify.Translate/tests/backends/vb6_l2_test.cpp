// cb-unity: alone
// Tests of the Visual Basic 6 back end (vb6_l2): the frozen L2 of the conformance corpus's C and C# programs written as VB6. No VB6 compiler is on this computer (or is needed
// to run these): what it writes is held to golden text (testdata/vb6) and what it declines to the reason; `translate conform --backends vb6` builds and runs the same output where
// VB6.EXE is installed, and says skipped otherwise.
//
// CB_VB6_DUMP=<folder> writes what each corpus program becomes (or "declined: <reason>") to <folder>/<case>.txt, and checks nothing: how the goldens are made.
// CB_VB6_CONFORM=1 runs the whole corpus through the adapters and prints each verdict.
#include "translate/backends/vb6_l2.hpp"

#include <iostream>

#include "base/config.hpp"
#include "core/arena.hpp"
#include "core/fs.hpp"
#include "core/json.hpp"
#include "core/testing.hpp"
#include "core/testing_work.hpp"
#include "core/text.hpp"
#include "conform/conform.hpp"
#include "l2/l2.hpp"
#include "translate/registry.hpp"
#include "translate/rules/c_csharp.hpp"

namespace {

namespace vl = cb::translate::backends::vb6_l2;
namespace l2ir = cb::translate::ir;
namespace cf = cb::translate::conform;
namespace stdfs = std::filesystem;
using cb::Json;

stdfs::path conform_file(const std::string& lang, const std::string& name) { return cb::testing::data_path("translate/testdata/conform/" + lang + "/" + name + ".l2.json"); }
stdfs::path golden(const std::string& name) { return cb::testing::data_path("translate/testdata/vb6/" + name); }

struct Written {
    bool ok = false;
    std::string why, text;
};

Written write(const std::string& lang, const std::string& name) {
    cb::Arena arena;
    std::vector<l2ir::Node*> units;
    for (const Json& doc : cb::json::load(conform_file(lang, name))) units.push_back(cb::translate::l2::from_json(arena, doc));
    Written w;
    if (lang == "c") {
        const auto r = cb::translate::rules::c_csharp::lower(arena, units);
        if (!r.declined.empty()) {
            w.why = "rule set c: " + cb::text::join(r.declined, "; ");
            return w;
        }
        units = r.units;
    }
    try {
        for (const vl::File& f : vl::files(units)) w.text += "==== " + f.path + "\n" + f.text;
        w.ok = true;
    } catch (const vl::Decline& d) {
        w.why = d.what();
    }
    return w;
}

cf::Environment environment() { return {cb::config::Config::load(cb::testing::data_path(".."))}; }

std::vector<cf::Result> conform(const std::vector<std::string>& constructs, const std::vector<std::string>& langs) {
    cf::Options options;
    options.backends = {"vb6"};
    options.constructs = constructs;
    options.langs = langs;
    options.work = cb::testing::work_path("conform-tests/vb6");
    options.refresh = true;
    const cf::Corpus corpus = cf::Corpus::load(cf::Corpus::default_root(environment().config));
    return cf::run(environment(), corpus, cb::translate::registry::standard(), options);
}

}  // namespace

namespace {

// The small procedural program frozen by hand (testdata/vb6/Sample.l2.json) written as VB6.
std::string sample_text() {
    cb::Arena arena;
    std::vector<l2ir::Node*> units;
    for (const Json& doc : cb::json::load(cb::testing::data_path("translate/testdata/vb6/Sample.l2.json"))) units.push_back(cb::translate::l2::from_json(arena, doc));
    std::string text;
    for (const vl::File& f : vl::files(units)) text += "==== " + f.path + "\n" + f.text;
    return text;
}

}  // namespace

CB_TEST("translate.vb6_l2.dump_the_corpus", [] {
    const std::string dir = cb::testing::opt_in("CB_VB6_DUMP", "the folder to write the corpus to");
    cb::fs::make_dirs(cb::fs::from_text(dir));
    cb::fs::write_text(cb::fs::from_text(dir) / "Sample.txt", sample_text());
    for (const Json& c : cb::json::load(cb::testing::data_path("translate/testdata/conform/index.json"))) {
        const std::string lang = c["lang"], name = c["name"];
        const Written w = write(lang, name);
        cb::fs::write_text(cb::fs::from_text(dir) / (lang + "_" + name + ".txt"), w.ok ? w.text : "declined: " + w.why + "\n");
    }
});

CB_TEST("translate.vb6_l2.conform_the_whole_corpus", [] {
    cb::testing::opt_in("CB_VB6_CONFORM", "any value, to run the whole corpus through the reference");
    for (const cf::Result& r : conform({}, {})) std::cout << r.case_id << ": " << cf::word(r.verdict) << " " << r.detail.substr(0, 300) << "\n";
});

CB_TEST("translate.vb6_l2.the_suite_waits_for_visual_basic_6", [] {
    const std::vector<cf::Result> r = conform({"recursion"}, {"c"});
    CB_CHECK_EQ(r.size(), std::size_t{1});
    if (r.size() != 1) return;
    CB_CHECK(r[0].verdict != cf::Verdict::NotWired);   // an adapter takes it
    if (!cf::missing_tool("vb6").empty()) CB_CHECK(r[0].verdict == cf::Verdict::Skipped);
});

CB_TEST("translate.vb6_l2.what_has_no_faithful_form_is_declined_with_its_reason", [] {
    struct Case {
        const char* lang;
        const char* name;
        const char* reason;
    };
    const Case cases[] = {{"csharp", "Properties", "property"},         {"csharp", "OperatorOverloading", "Type holds data only"}, {"java", "Generics", "generic"},
                          {"csharp", "GotoSwitch", "falls through"},     {"java", "LabelledLoops", "Continue"},                     {"csharp", "CheckedUnsigned", "unsigned"},
                          {"java", "Recursion", "IIf"},                  {"csharp", "Delegates", "delegate"},                       {"java", "Inheritance", "instance field"},
                          {"c", "pointers", "pointer"},                  {"java", "Exceptions", "inherit"}};
    for (const Case& c : cases) {
        const Written w = write(c.lang, c.name);
        if (w.ok || w.why.find(c.reason) == std::string::npos)
            cb::testing::record_failure(__FILE__, __LINE__, std::string(c.name) + ": expected a refusal mentioning '" + c.reason + "', got " + (w.ok ? "a program" : "'" + w.why + "'"));
    }
});

// A small procedural C# program (a struct, a static variable, a loop, a switch, calls) frozen by hand as L2: the shape of what VB6 can carry.
CB_TEST("translate.vb6_l2.a_procedural_program_is_written_as_a_module_and_held_to_golden_text", [] {
    const std::string text = sample_text();
    CB_CHECK_EQ(text, cb::fs::read_text(cb::testing::data_path("translate/testdata/vb6/Sample.vb6.txt")));
    CB_CHECK(text.find("Public Type Pt") != std::string::npos);
    CB_CHECK(text.find("Select Case") != std::string::npos);
    CB_CHECK(text.find("OverflowCheck=-1") != std::string::npos);
});
