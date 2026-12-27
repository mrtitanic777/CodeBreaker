// cb-unity: alone
// Tests of the VB.NET back end for class-shaped L2 (vbnet_l2): the frozen L2 of the conformance corpus's C#, Java and C programs, written as Visual Basic, built with
// the SDK's vbc and run -- each must print what the reference prints (the conformance suite's own proof, run here for a fixed set of programs; the whole matrix is
// `translate conform --backends vbnet`). What it declines is held to the reason, and what it writes to golden text.
//
// CB_VB_DUMP=<folder> writes what each corpus program becomes (or "declined: <reason>") to <folder>/<case>.txt, and checks nothing: how the goldens are made.
// CB_VB_CONFORM=1 runs the whole corpus through the adapters and prints each verdict.
#include "translate/backends/vbnet_l2.hpp"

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

namespace vl = cb::translate::backends::vbnet_l2;
namespace l2ir = cb::translate::ir;
namespace cf = cb::translate::conform;
namespace stdfs = std::filesystem;
using cb::Json;

stdfs::path conform_file(const std::string& lang, const std::string& name) { return cb::testing::data_path("translate/testdata/conform/" + lang + "/" + name + ".l2.json"); }
stdfs::path golden(const std::string& name) { return cb::testing::data_path("translate/testdata/vbnet/" + name); }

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
    options.backends = {"vbnet"};
    options.constructs = constructs;
    options.langs = langs;
    options.work = cb::testing::work_path("conform-tests/vbnet");
    options.refresh = true;
    const cf::Corpus corpus = cf::Corpus::load(cf::Corpus::default_root(environment().config));
    return cf::run(environment(), corpus, cb::translate::registry::standard(), options);
}

}  // namespace

CB_TEST("translate.vbnet_l2.dump_the_corpus", [] {
    const std::string dir = cb::testing::opt_in("CB_VB_DUMP", "the folder to write the corpus to");
    cb::fs::make_dirs(cb::fs::from_text(dir));
    for (const Json& c : cb::json::load(cb::testing::data_path("translate/testdata/conform/index.json"))) {
        const std::string lang = c["lang"], name = c["name"];
        const Written w = write(lang, name);
        cb::fs::write_text(cb::fs::from_text(dir) / (lang + "_" + name + ".txt"), w.ok ? w.text : "declined: " + w.why + "\n");
    }
});

CB_TEST("translate.vbnet_l2.conform_the_whole_corpus", [] {
    cb::testing::opt_in("CB_VB_CONFORM", "any value, to run the whole corpus through the reference");
    for (const cf::Result& r : conform({}, {})) std::cout << r.case_id << ": " << cf::word(r.verdict) << " " << r.detail.substr(0, 300) << "\n";
});

CB_TEST("translate.vbnet_l2.programs_it_writes_build_with_vbc_and_print_what_the_reference_prints", [] {
    if (const std::string missing = cf::missing_tool("dotnet"); !missing.empty()) throw cb::testing::Skipped("needs " + missing);
    const std::pair<const char*, const char*> cases[] = {{"inheritance", "java"}, {"structs_by_value", "csharp"}, {"virtual_dispatch", "csharp"}, {"nested_static", "csharp"}};
    for (const auto& [construct, lang] : cases) {
        const std::vector<cf::Result> r = conform({construct}, {lang});
        CB_CHECK_EQ(r.size(), std::size_t{1});
        if (r.size() == 1 && r[0].verdict != cf::Verdict::Agrees)
            cb::testing::record_failure(__FILE__, __LINE__, std::string(construct) + "." + lang + ": " + std::string(cf::word(r[0].verdict)) + " " + r[0].detail);
    }
});

CB_TEST("translate.vbnet_l2.what_has_no_faithful_form_is_declined_with_its_reason", [] {
    struct Case {
        const char* lang;
        const char* name;
        const char* reason;
    };
    const Case cases[] = {{"csharp", "Properties", "init accessor"}, {"csharp", "OperatorOverloading", "operator"}, {"java", "FloatingPoint", "floating-point"}, {"java", "Interfaces", "default method"},
                          {"java", "LabelledLoops", "continues"}, {"java", "Records", "record"}, {"c", "pointers", "pointer"}};
    for (const Case& c : cases) {
        const Written w = write(c.lang, c.name);
        if (w.ok || w.why.find(c.reason) == std::string::npos)
            cb::testing::record_failure(__FILE__, __LINE__, std::string(c.name) + ": expected a refusal mentioning '" + c.reason + "', got " + (w.ok ? "a program" : "'" + w.why + "'"));
    }
});

CB_TEST("translate.vbnet_l2.the_programs_it_writes_are_the_goldens", [] {
    const std::pair<const char*, const char*> cases[] = {{"java", "Inheritance"}, {"csharp", "StructsByValue"}, {"csharp", "VirtualNew"}};
    for (const auto& [lang, name] : cases) {
        const Written w = write(lang, name);
        const std::string path = std::string(lang) + "_" + name + ".vb.txt";
        if (!w.ok) {
            cb::testing::record_failure(__FILE__, __LINE__, std::string(name) + " was declined: " + w.why);
            continue;
        }
        if (!stdfs::exists(golden(path))) {
            cb::testing::record_failure(__FILE__, __LINE__, "no golden " + path);
            continue;
        }
        CB_CHECK_EQ(w.text, cb::fs::read_text(golden(path)));
    }
});
