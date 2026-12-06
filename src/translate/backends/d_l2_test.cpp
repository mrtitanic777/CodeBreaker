// cb-unity: alone
// Tests of the D back end (d_l2): the frozen L2 of the conformance corpus's programs written as D. What it writes is held to what it declines, with the reason; `translate conform
// --backends d` builds and runs the same output with LDC (toolchains/ldc, CB_LDC2, under Visual Studio's linker) and says skipped where LDC is absent.
//
// CB_D_DUMP=<folder> writes what each corpus program becomes (or "declined: <reason>") to <folder>/<case>.txt, and checks nothing: how the goldens are made.
// CB_D_CONFORM=1 runs the whole corpus through the adapters and prints each verdict.
#include "translate/backends/d_l2.hpp"

#include <algorithm>
#include <iostream>

#include "base/config.hpp"
#include "core/arena.hpp"
#include "core/env.hpp"
#include "core/fs.hpp"
#include "core/process.hpp"
#include "translate/backends/toolfind.hpp"
#include "core/json.hpp"
#include "core/testing.hpp"
#include "core/text.hpp"
#include "translate/conform.hpp"
#include "translate/l2.hpp"
#include "translate/registry.hpp"
#include "translate/rules/c_csharp.hpp"

namespace {

namespace vl = cb::translate::backends::d_l2;
namespace l2ir = cb::translate::ir;
namespace cf = cb::translate::conform;
namespace stdfs = std::filesystem;
using cb::Json;

stdfs::path conform_file(const std::string& lang, const std::string& name) { return cb::testing::data_path("translate/testdata/conform/" + lang + "/" + name + ".l2.json"); }
stdfs::path golden(const std::string& name) { return cb::testing::data_path("translate/testdata/d/" + name); }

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
    options.backends = {"d"};
    options.constructs = constructs;
    options.langs = langs;
    options.work = cb::testing::data_path("../work/conform-tests/swift");
    options.refresh = true;
    const cf::Corpus corpus = cf::Corpus::load(cf::Corpus::default_root(environment().config));
    return cf::run(environment(), corpus, cb::translate::registry::standard(), options);
}

}  // namespace

namespace {

// The small procedural program frozen by hand (testdata/d/Sample.l2.json) written as D.
std::string sample_text() {
    cb::Arena arena;
    std::vector<l2ir::Node*> units;
    for (const Json& doc : cb::json::load(cb::testing::data_path("translate/testdata/vb6/Sample.l2.json"))) units.push_back(cb::translate::l2::from_json(arena, doc));
    std::string text;
    for (const vl::File& f : vl::files(units)) text += "==== " + f.path + "\n" + f.text;
    return text;
}

}  // namespace

CB_TEST("translate.d_l2.dump_the_corpus", [] {
    const std::string dir = cb::testing::opt_in("CB_D_DUMP", "the folder to write the corpus to");
    cb::fs::make_dirs(cb::fs::from_text(dir));
    cb::fs::write_text(cb::fs::from_text(dir) / "Sample.txt", sample_text());
    for (const Json& c : cb::json::load(cb::testing::data_path("translate/testdata/conform/index.json"))) {
        const std::string lang = c["lang"], name = c["name"];
        const Written w = write(lang, name);
        cb::fs::write_text(cb::fs::from_text(dir) / (lang + "_" + name + ".txt"), w.ok ? w.text : "declined: " + w.why + "\n");
    }
});

CB_TEST("translate.d_l2.conform_the_whole_corpus", [] {
    cb::testing::opt_in("CB_D_CONFORM", "any value, to run the whole corpus through the reference");
    for (const cf::Result& r : conform({}, {})) std::cout << r.case_id << ": " << cf::word(r.verdict) << " " << r.detail.substr(0, 300) << "\n";
});

CB_TEST("translate.d_l2.what_has_no_faithful_form_is_declined_with_its_reason", [] {
    struct Case {
        const char* lang;
        const char* name;
        const char* reason;
    };
    const Case cases[] = {{"csharp", "Properties", "property"}, {"java", "Generics", "generic"}, {"java", "Enums", "compareTo"}, 
                          {"csharp", "Delegates", "delegate"}, {"c", "pointers", "pointer"}};
    for (const Case& c : cases) {
        const Written w = write(c.lang, c.name);
        if (w.ok || w.why.find(c.reason) == std::string::npos)
            cb::testing::record_failure(__FILE__, __LINE__, std::string(c.name) + ": expected a refusal mentioning '" + c.reason + "', got " + (w.ok ? "a program" : "'" + w.why + "'"));
    }
});

// A small procedural C# program (a struct, a static variable, a loop, a switch, calls) frozen by hand as L2: the shape of what Swift can carry.
CB_TEST("translate.d_l2.a_procedural_program_is_written_and_held_to_golden_text", [] {
    const std::string text = sample_text();
    CB_CHECK_EQ(text, cb::fs::read_text(cb::testing::data_path("translate/testdata/d/Sample.d.txt")));
});


// The float-to-text rules: Java's Double.toString and Float.toString and C#'s ToString(), as the helpers the back end writes give them, run with LDC (skipped where it is absent).
CB_TEST("translate.d_l2.floating_point_text_follows_the_sources_rules", [] {
    CB_WINDOWS_ONLY("it builds with LDC through cmd.exe and vcvars64.bat");
    const auto ldc = vl::find_ldc();
    if (!ldc) throw cb::testing::Skipped("needs LDC (the D compiler)");
    const auto vcvars = cb::translate::backends::toolfind::vcvars();
    if (!vcvars) throw cb::testing::Skipped("needs Visual Studio's vcvars64.bat");
    struct Row {
        const char* call;
        const char* expected;
    };
    const Row rows[] = {
        {"cb_jfloat(1.0)", "1.0"}, {"cb_jfloat(0.1)", "0.1"}, {"cb_jfloat(100.0)", "100.0"}, {"cb_jfloat(123456.789)", "123456.789"}, {"cb_jfloat(1.0e7)", "1.0E7"}, {"cb_jfloat(9999999.0)", "9999999.0"},
        {"cb_jfloat(0.001)", "0.001"}, {"cb_jfloat(0.0001)", "1.0E-4"}, {"cb_jfloat(-2.5)", "-2.5"}, {"cb_jfloat(-0.0)", "-0.0"}, {"cb_jfloat(0.0)", "0.0"}, {"cb_jfloat(1.5e300)", "1.5E300"},
        {"cb_jfloat(double.nan)", "NaN"}, {"cb_jfloat(double.infinity)", "Infinity"}, {"cb_jfloat(0.1f)", "0.1"}, {"cb_jfloat(3.4028235e38f)", "3.4028235E38"}, {"cb_jfloat(16777216.0f)", "1.6777216E7"},
        {"cb_cfloat(1.0)", "1"}, {"cb_cfloat(0.1)", "0.1"}, {"cb_cfloat(123456.789)", "123456.789"}, {"cb_cfloat(1.0e15)", "1E+15"}, {"cb_cfloat(123456789012345.0)", "123456789012345"},
        {"cb_cfloat(0.0001)", "0.0001"}, {"cb_cfloat(0.00001)", "1E-05"}, {"cb_cfloat(-2.5)", "-2.5"}, {"cb_cfloat(1.5e300)", "1.5E+300"}, {"cb_cfloat(double.nan)", "NaN"}, {"cb_cfloat(0.1f)", "0.1"}};
    const std::string nl = "\n", cr = "\r";
    std::string body, expected;
    for (const Row& r : rows) {
        body += std::string("    writeln(") + r.call + ");" + nl;
        expected += std::string(r.expected) + nl;
    }
    const stdfs::path dir = cb::testing::data_path("../work/d-float-test");
    stdfs::remove_all(dir);
    cb::fs::make_dirs(dir);
    cb::fs::write_text(dir / "app.d", "import std.stdio;" + nl + "import std.conv;" + nl + "import std.string;" + nl + nl + vl::float_helpers() + "void main() {" + nl + body + "}" + nl);
    cb::fs::write_text(dir / "build.cmd", "@echo off" + cr + nl + "call \"" + cb::fs::to_text(*vcvars) + "\" >nul 2>&1" + cr + nl + "\"" + cb::fs::to_text(*ldc) +
                                              "\" -O0 -of=app.exe app.d" + cr + nl);
    cb::process::ProcessSpec build;
    build.argv = {"cmd.exe", "/c", cb::fs::to_text(dir / "build.cmd")};
    build.cwd = dir;
    build.err = cb::process::Capture::Merge;
    const cb::process::ProcessResult b = cb::process::run(build);
    if (!stdfs::exists(dir / "app.exe")) {
        cb::testing::record_failure(__FILE__, __LINE__, std::string("ldc2: ") + std::string(cb::as_text(b.out)));
        return;
    }
    cb::process::ProcessSpec go;
    go.argv = {cb::fs::to_text(dir / "app.exe")};
    go.env["PATH"] = cb::fs::to_text(ldc->parent_path()) + ";" + cb::env::get("PATH").value_or("");
    const cb::process::ProcessResult ran = cb::process::run(go);
    std::string out(cb::as_text(ran.out));
    out.erase(std::remove(out.begin(), out.end(), '\r'), out.end());
    CB_CHECK_EQ(out, expected);
    stdfs::remove_all(dir);
});

// What `translate conform --backend d` proves by running (agrees with the reference): written here, with the construct that made each possible.
CB_TEST("translate.d_l2.character_literals_a_default_in_the_middle_and_interface_defaults_are_written", [] {
    struct Case {
        const char* lang;
        const char* name;
        const char* marker;
    };
    const Case cases[] = {{"java", "Recursion", "'a'"},                         // a character literal written as text
                          {"java", "SwitchFallthrough", "goto default;"},       // a case that falls into a default that is not the next `case`
                          {"java", "InterfaceDefaultBasic", "escribe() {"},      // a default method written in the class that does not supply its own
                          {"java", "EnumsBasic", "[] cb_values;"},   // an enum: a final class whose constants are made when the program starts, with a name and an ordinal
                          {"csharp", "InterfaceDefaultBasic", "escribe() {"},
                          {"java", "RecordsBasic", "override string toString()"}, {"csharp", "EnumsBasic", "cb_values"}, {"java", "LabelledLoops", ": for ("}, {"java", "LambdasBasic", "int delegate(int)"}, {"csharp", "MethodRefsBasic", "delegate(int)"}, {"java", "Records", "catch (Cb_IllegalArgumentException e)"}};   // a record: a class whose accessors, toString, equals and hashCode the L2 holds
    for (const Case& c : cases) {
        const Written w = write(c.lang, c.name);
        if (!w.ok || w.text.find(c.marker) == std::string::npos)
            cb::testing::record_failure(__FILE__, __LINE__, std::string(c.name) + ": expected a program with '" + c.marker + "', got " + (w.ok ? "one without" : "'" + w.why + "'"));
    }
});
