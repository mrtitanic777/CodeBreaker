// cb-unity: alone
// Tests of the Objective-C back end (objc_l2): the frozen L2 of the conformance corpus's C and C# programs written as Objective-C. What it writes is held to golden text (testdata/objc)
// and what it declines to the reason; `translate conform --backends objc` builds and runs the same output with clang and libobjc2 (toolchains/msys2) where they are installed.
//
// CB_OBJC_DUMP=<folder> writes what each corpus program becomes (or "declined: <reason>") to <folder>/<case>.txt, and checks nothing: how the goldens are made.
// CB_OBJC_CONFORM=1 runs the whole corpus through the adapters and prints each verdict.
#include "translate/backends/objc_l2.hpp"

#include <iostream>

#include "core/process.hpp"

#include "base/config.hpp"
#include "core/arena.hpp"
#include "core/fs.hpp"
#include "core/json.hpp"
#include "core/testing.hpp"
#include "core/testing_work.hpp"
#include "core/text.hpp"
#include "core/tools.hpp"
#include "conform/conform.hpp"
#include "l2/l2.hpp"
#include "translate/registry.hpp"
#include "translate/rules/c_csharp.hpp"

namespace {

namespace vl = cb::translate::backends::objc_l2;
namespace l2ir = cb::translate::ir;
namespace cf = cb::translate::conform;
namespace stdfs = std::filesystem;
using cb::Json;

stdfs::path conform_file(const std::string& lang, const std::string& name) { return cb::testing::data_path("translate/testdata/conform/" + lang + "/" + name + ".l2.json"); }
stdfs::path golden(const std::string& name) { return cb::testing::data_path("translate/testdata/objc/" + name); }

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
    options.backends = {"objc"};
    options.constructs = constructs;
    options.langs = langs;
    options.work = cb::testing::work_path("conform-tests/objc");
    options.refresh = true;
    const cf::Corpus corpus = cf::Corpus::load(cf::Corpus::default_root(environment().config));
    return cf::run(environment(), corpus, cb::translate::registry::standard(), options);
}

}  // namespace

namespace {

// The small procedural program frozen by hand (testdata/objc/Sample.l2.json) written as Objective-C.
std::string sample_text() {
    cb::Arena arena;
    std::vector<l2ir::Node*> units;
    for (const Json& doc : cb::json::load(cb::testing::data_path("translate/testdata/vb6/Sample.l2.json"))) units.push_back(cb::translate::l2::from_json(arena, doc));
    std::string text;
    for (const vl::File& f : vl::files(units)) text += "==== " + f.path + "\n" + f.text;
    return text;
}

}  // namespace

CB_TEST("translate.objc_l2.dump_the_corpus", [] {
    const std::string dir = cb::testing::opt_in("CB_OBJC_DUMP", "the folder to write the corpus to");
    cb::fs::make_dirs(cb::fs::from_text(dir));
    cb::fs::write_text(cb::fs::from_text(dir) / "Sample.txt", sample_text());
    for (const Json& c : cb::json::load(cb::testing::data_path("translate/testdata/conform/index.json"))) {
        const std::string lang = c["lang"], name = c["name"];
        const Written w = write(lang, name);
        cb::fs::write_text(cb::fs::from_text(dir) / (lang + "_" + name + ".txt"), w.ok ? w.text : "declined: " + w.why + "\n");
    }
});

CB_TEST("translate.objc_l2.conform_the_whole_corpus", [] {
    cb::testing::opt_in("CB_OBJC_CONFORM", "any value, to run the whole corpus through the reference");
    for (const cf::Result& r : conform({}, {})) std::cout << r.case_id << ": " << cf::word(r.verdict) << " " << r.detail.substr(0, 300) << "\n";
});

CB_TEST("translate.objc_l2.what_has_no_faithful_form_is_declined_with_its_reason", [] {
    struct Case {
        const char* lang;
        const char* name;
        const char* reason;
    };
    const Case cases[] = {{"csharp", "Properties", "property"}, {"java", "Generics", "generic"}, {"java", "Interfaces", "Lambda"}, {"java", "Exceptions", "ArrayIndexOutOfBoundsException"},
                          {"csharp", "Delegates", "delegate"}, {"c", "pointers", "pointer"}};
    for (const Case& c : cases) {
        const Written w = write(c.lang, c.name);
        if (w.ok || w.why.find(c.reason) == std::string::npos)
            cb::testing::record_failure(__FILE__, __LINE__, std::string(c.name) + ": expected a refusal mentioning '" + c.reason + "', got " + (w.ok ? "a program" : "'" + w.why + "'"));
    }
});

// A small procedural C# program (a struct, a static variable, a loop, a switch, calls) frozen by hand as L2: the shape of what Objective-C can carry.
CB_TEST("translate.objc_l2.a_procedural_program_is_written_and_held_to_golden_text", [] {
    const std::string text = sample_text();
    CB_CHECK_EQ(text, cb::fs::read_text(cb::testing::data_path("translate/testdata/objc/Sample.objc.txt")));
});

// The sample program's Objective-C is built and run on libobjc2 where the project's toolchains/msys2 has it (a stand-in for Foundation's header gives the root class), and type-checked with clang otherwise.
CB_TEST("translate.objc_l2.the_sample_type_checks_with_clang", [] {
    const auto clang = cb::tools::find(cb::tools::Program::mingw_clang);
    const auto runtime = vl::find_runtime();
    if (!clang || !runtime) throw cb::testing::Skipped("needs clang and the libobjc2 runtime (toolchains/msys2); the stub header imports the runtime's own");
    cb::Arena arena;
    std::vector<l2ir::Node*> units;
    for (const Json& doc : cb::json::load(cb::testing::data_path("translate/testdata/vb6/Sample.l2.json"))) units.push_back(cb::translate::l2::from_json(arena, doc));
    const stdfs::path dir = cb::testing::work_path("objc-check");
    stdfs::remove_all(dir);
    cb::fs::make_dirs(dir / "Foundation");
    cb::fs::write_text(dir / "Foundation" / "Foundation.h", vl::stub_foundation_header());
    for (const vl::File& f : vl::files(units)) cb::fs::write_text(dir / cb::fs::from_text(f.path), f.text);
    cb::process::ProcessSpec spec;
    spec.argv = {cb::fs::to_text(*clang), "-x", "objective-c", "-fobjc-runtime=gnustep-2.0", "-fsyntax-only", "-fwrapv", "-I" + cb::fs::to_text(dir), "-I" + cb::fs::to_text(*runtime / "include"), cb::fs::to_text(dir / "Program.m")};
    spec.err = cb::process::Capture::Merge;
    const cb::process::ProcessResult r = cb::process::run(spec);
    if (r.exit_code != 0) cb::testing::record_failure(__FILE__, __LINE__, std::string("clang: ") + std::string(cb::as_text(r.out)));
    stdfs::remove_all(dir);
});

// What `translate conform --backend objc` proves by running: one-dimensional arrays of the primitive types (a reference to a length and the elements) and, for the recursion program, characters.
CB_TEST("translate.objc_l2.arrays_and_characters_are_written", [] {
    struct Case {
        const char* lang;
        const char* name;
        const char* marker;
    };
    const Case cases[] = {{"java", "ArrayLoops", "CBArr_int"}, {"java", "Recursion", "->data["}, {"java", "RecordsBasic", "[a toString]"}, {"java", "OverflowDivision", "cb_div("}, {"java", "StringsBasic", "strlen("}, {"java", "InterfaceDefaultBasic", "@protocol "}, {"csharp", "EnumsBasic", "_cb_values"}, {"java", "Records", "@catch (Cb_IllegalArgumentException *e)"}};
    for (const Case& c : cases) {
        const Written w = write(c.lang, c.name);
        if (!w.ok || w.text.find(c.marker) == std::string::npos)
            cb::testing::record_failure(__FILE__, __LINE__, std::string(c.name) + ": expected a program with '" + c.marker + "', got " + (w.ok ? "one without" : "'" + w.why + "'"));
    }
});

CB_TEST("translate.objc_l2.floating_point_text_and_arrays_of_objects_are_written", [] {
    const Written w = write("java", "VirtualDispatch");
    if (!w.ok || w.text.find("cb_jfloat(") == std::string::npos) cb::testing::record_failure(__FILE__, __LINE__, w.ok ? "VirtualDispatch: no cb_jfloat(" : "VirtualDispatch: declined: " + w.why);
});

// A Java enum is a class of the program: its constants are made by a function that runs before main, each with a name and an ordinal, `values()` is an array of them, a switch is over the ordinal.
CB_TEST("translate.objc_l2.enums_are_classes_with_a_name_and_an_ordinal", [] {
    const Written w = write("java", "EnumsBasic");
    if (!w.ok || w.text.find("_cb_values") == std::string::npos || w.text.find("cb_ordinal") == std::string::npos)
        cb::testing::record_failure(__FILE__, __LINE__, w.ok ? "EnumsBasic: no values array or no ordinal" : "EnumsBasic: declined: " + w.why);
    if (write("java", "Enums").ok) cb::testing::record_failure(__FILE__, __LINE__, "Enums: constants with bodies of their own and compareTo are not written yet, expected a refusal");
});
