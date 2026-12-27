// cb-unity: alone
// Tests of the Swift back end (swift_l2): the frozen L2 of the conformance corpus's C and C# programs written as Swift. What it writes is held to golden text (testdata/swift) and
// what it declines to the reason; `translate conform --backends swift` builds and runs the same output with swiftc (toolchains/swift, CB_SWIFTC) and says skipped where Swift is absent.
//
// CB_SWIFT_DUMP=<folder> writes what each corpus program becomes (or "declined: <reason>") to <folder>/<case>.txt, and checks nothing: how the goldens are made.
// CB_SWIFT_CONFORM=1 runs the whole corpus through the adapters and prints each verdict.
#include "translate/backends/swift_l2.hpp"

#include <iostream>

#include <nlohmann/json.hpp>

#include "base/config.hpp"
#include "core/arena.hpp"
#include "core/error.hpp"
#include "core/fs.hpp"
#include "core/json.hpp"
#include "core/testing.hpp"
#include "core/testing_work.hpp"
#include "core/text.hpp"
#include "conform/conform.hpp"
#include "l2/l2.hpp"
#include "translate/frontends/swift/parser.hpp"
#include "translate/registry.hpp"
#include "translate/rules/c_csharp.hpp"

namespace {

namespace vl = cb::translate::backends::swift_l2;
namespace l2ir = cb::translate::ir;
namespace cf = cb::translate::conform;
namespace stdfs = std::filesystem;
using cb::Json;

stdfs::path conform_file(const std::string& lang, const std::string& name) { return cb::testing::data_path("translate/testdata/conform/" + lang + "/" + name + ".l2.json"); }
stdfs::path golden(const std::string& name) { return cb::testing::data_path("translate/testdata/swift/" + name); }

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
    options.backends = {"swift"};
    options.constructs = constructs;
    options.langs = langs;
    options.work = cb::testing::work_path("conform-tests/swift");
    options.refresh = true;
    const cf::Corpus corpus = cf::Corpus::load(cf::Corpus::default_root(environment().config));
    return cf::run(environment(), corpus, cb::translate::registry::standard(), options);
}

}  // namespace

namespace {

// The small procedural program frozen by hand (testdata/swift/Sample.l2.json) written as Swift.
std::string sample_text() {
    cb::Arena arena;
    std::vector<l2ir::Node*> units;
    for (const Json& doc : cb::json::load(cb::testing::data_path("translate/testdata/vb6/Sample.l2.json"))) units.push_back(cb::translate::l2::from_json(arena, doc));
    std::string text;
    for (const vl::File& f : vl::files(units)) text += "==== " + f.path + "\n" + f.text;
    return text;
}

}  // namespace

CB_TEST("translate.swift_l2.dump_the_corpus", [] {
    const std::string dir = cb::testing::opt_in("CB_SWIFT_DUMP", "the folder to write the corpus to");
    cb::fs::make_dirs(cb::fs::from_text(dir));
    cb::fs::write_text(cb::fs::from_text(dir) / "Sample.txt", sample_text());
    for (const Json& c : cb::json::load(cb::testing::data_path("translate/testdata/conform/index.json"))) {
        const std::string lang = c["lang"], name = c["name"];
        const Written w = write(lang, name);
        cb::fs::write_text(cb::fs::from_text(dir) / (lang + "_" + name + ".txt"), w.ok ? w.text : "declined: " + w.why + "\n");
    }
});

CB_TEST("translate.swift_l2.conform_the_whole_corpus", [] {
    cb::testing::opt_in("CB_SWIFT_CONFORM", "any value, to run the whole corpus through the reference");
    for (const cf::Result& r : conform({}, {})) std::cout << r.case_id << ": " << cf::word(r.verdict) << " " << r.detail.substr(0, 300) << "\n";
});

CB_TEST("translate.swift_l2.what_has_no_faithful_form_is_declined_with_its_reason", [] {
    struct Case {
        const char* lang;
        const char* name;
        const char* reason;
    };
    const Case cases[] = {{"csharp", "Properties", "property"}, {"java", "Generics", "generic"}, {"java", "Interfaces", "lambda"}, {"java", "Exceptions", "library class"},
                          {"csharp", "Delegates", "delegate"}, {"c", "pointers", "pointer"}};
    for (const Case& c : cases) {
        const Written w = write(c.lang, c.name);
        if (w.ok || w.why.find(c.reason) == std::string::npos)
            cb::testing::record_failure(__FILE__, __LINE__, std::string(c.name) + ": expected a refusal mentioning '" + c.reason + "', got " + (w.ok ? "a program" : "'" + w.why + "'"));
    }
});

// A small procedural C# program (a struct, a static variable, a loop, a switch, calls) frozen by hand as L2: the shape of what Swift can carry.
CB_TEST("translate.swift_l2.a_procedural_program_is_written_and_held_to_golden_text", [] {
    const std::string text = sample_text();
    CB_CHECK_EQ(text, cb::fs::read_text(cb::testing::data_path("translate/testdata/swift/Sample.swift.txt")));
});

// What `translate conform --backend swift` proves by running: one-dimensional arrays of the primitive types (a reference to a length and the elements) and, for the recursion program, characters.
CB_TEST("translate.swift_l2.arrays_and_characters_are_written", [] {
    struct Case {
        const char* lang;
        const char* name;
        const char* marker;
    };
    const Case cases[] = {{"java", "ArrayLoops", "CBArray<Int32>"}, {"java", "Recursion", "UInt16"}, {"csharp", "StructsBasic", "init() {}"}, {"csharp", "StructsByValue", "CBArray<"}, {"java", "RecordsBasic", "cb_strhash("}, {"java", "Globals", "let cb_t"}, {"java", "LambdasBasic", "(Int32) -> Int32"}, {"csharp", "MethodRefsBasic", "-> Int32 in"}, {"java", "OverflowDivision", "cb_div("}, {"java", "InterfaceDefaultBasic", "protocol InterfaceDefaultBasic"}, {"csharp", "EnumsBasic", "cb_values"}, {"java", "Inheritance", "has \\("}};
    for (const Case& c : cases) {
        const Written w = write(c.lang, c.name);
        if (!w.ok || w.text.find(c.marker) == std::string::npos)
            cb::testing::record_failure(__FILE__, __LINE__, std::string(c.name) + ": expected a program with '" + c.marker + "', got " + (w.ok ? "one without" : "'" + w.why + "'"));
    }
});

CB_TEST("translate.swift_l2.floating_point_text_and_arrays_of_objects_are_written", [] {
    const Written w = write("java", "VirtualDispatch");
    if (!w.ok || w.text.find("cb_jfloat(") == std::string::npos) cb::testing::record_failure(__FILE__, __LINE__, w.ok ? "VirtualDispatch: no cb_jfloat(" : "VirtualDispatch: declined: " + w.why);
});

// A Java enum is a class of the program: its constants are made on first use with a name and an ordinal, `values()` is an array of them, a switch is over the ordinal.
CB_TEST("translate.swift_l2.enums_are_classes_with_a_name_and_an_ordinal", [] {
    const Written w = write("java", "EnumsBasic");
    if (!w.ok || w.text.find("cb_values") == std::string::npos || w.text.find("cb_ordinal") == std::string::npos)
        cb::testing::record_failure(__FILE__, __LINE__, w.ok ? "EnumsBasic: no values array or no ordinal" : "EnumsBasic: declined: " + w.why);
    if (write("java", "Enums").ok) cb::testing::record_failure(__FILE__, __LINE__, "Enums: constants with bodies of their own and compareTo are not written yet, expected a refusal");
});

// Everything the back end writes reads back through CodeBreaker's own Swift reader.
CB_TEST("translate.swift_l2.every_program_written_reads_back", [] {
    std::size_t programs = 0;
    for (const Json& c : cb::json::load(cb::testing::data_path("translate/testdata/conform/index.json"))) {
        const std::string name = c["name"];
        const Written w = write(c["lang"], name);
        if (!w.ok) continue;
        ++programs;
        try {
            cb::Arena arena;
            const std::string text = w.text.substr(w.text.find('\n') + 1);   // (without the `==== main.swift` line)
            const auto file = cb::translate::frontends::swift::parse(arena, text, name + ".swift");
            CB_CHECK(file.size() > 1);
        } catch (const cb::ParseError& e) {
            cb::testing::record_failure(__FILE__, __LINE__, e.what());
        }
    }
    CB_CHECK(programs >= 20);
});

// Built with swiftc where there is one, else with CodeBreaker's own Swift compiler, and run: each prints what the original does.
CB_TEST("translate.swift_l2.every_program_behaves_as_the_reference", [] {
    std::size_t same = 0;
    for (const cf::Result& r : conform({}, {"c", "csharp", "java"})) {
        if (r.verdict == cf::Verdict::Skipped) throw cb::testing::Skipped(r.detail);
        if (r.verdict == cf::Verdict::Refused) continue;
        if (r.verdict == cf::Verdict::Agrees) ++same;
        else cb::testing::record_failure(__FILE__, __LINE__, r.case_id + ": " + std::string(cf::word(r.verdict)) + " " + r.detail.substr(0, 400));
    }
    CB_CHECK(same >= 22);
});
