// cb-unity: alone
// Tests of the procedural back ends (proc_l2: Fortran, Ada, Zig): the frozen L2 of the conformance corpus's programs written in each. What they write is held to golden text
// (testdata/proc) and what they decline to the reason; `translate conform --backends fortran,ada,zig` builds and runs the same output with gfortran, GNAT and Zig
// (toolchains/msys2, toolchains/zig) and says skipped where a compiler is absent.
//
// CB_PROC_DUMP=<folder> writes what each corpus program becomes in each dialect (or "declined: <reason>") to <folder>/<dialect>_<case>.txt, and checks nothing: how the goldens are made.
// CB_PROC_CONFORM=1 runs the whole corpus through the adapters and prints each verdict.
#include "translate/backends/proc_l2.hpp"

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

namespace pl = cb::translate::backends::proc_l2;
namespace l2ir = cb::translate::ir;
namespace cf = cb::translate::conform;
namespace stdfs = std::filesystem;
using cb::Json;

const char* dialect_name(pl::Dialect d) { return d == pl::Dialect::Fortran ? "fortran" : d == pl::Dialect::Ada ? "ada" : "zig"; }
stdfs::path conform_file(const std::string& lang, const std::string& name) { return cb::testing::data_path("translate/testdata/conform/" + lang + "/" + name + ".l2.json"); }

struct Written {
    bool ok = false;
    std::string why, text;
};

Written write(pl::Dialect d, const std::string& lang, const std::string& name) {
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
        for (const pl::File& f : pl::files(units, d)) w.text += "==== " + f.path + "\n" + f.text;
        w.ok = true;
    } catch (const pl::Decline& e) {
        w.why = e.what();
    }
    return w;
}

cf::Environment environment() { return {cb::config::Config::load(cb::testing::data_path(".."))}; }

std::vector<cf::Result> conform(const std::string& backend) {
    cf::Options options;
    options.backends = {backend};
    options.work = cb::testing::work_path("conform-tests/" + backend);
    options.refresh = true;
    const cf::Corpus corpus = cf::Corpus::load(cf::Corpus::default_root(environment().config));
    return cf::run(environment(), corpus, cb::translate::registry::standard(), options);
}

}  // namespace

CB_TEST("translate.proc_l2.dump_the_corpus", [] {
    const std::string dir = cb::testing::opt_in("CB_PROC_DUMP", "the folder to write the corpus to");
    cb::fs::make_dirs(cb::fs::from_text(dir));
    for (const pl::Dialect d : {pl::Dialect::Fortran, pl::Dialect::Ada, pl::Dialect::Zig})
        for (const Json& c : cb::json::load(cb::testing::data_path("translate/testdata/conform/index.json"))) {
            const std::string lang = c["lang"], name = c["name"];
            const Written w = write(d, lang, name);
            cb::fs::write_text(cb::fs::from_text(dir) / (std::string(dialect_name(d)) + "_" + lang + "_" + name + ".txt"), w.ok ? w.text : "declined: " + w.why + "\n");
        }
});

CB_TEST("translate.proc_l2.conform_the_whole_corpus", [] {
    cb::testing::opt_in("CB_PROC_CONFORM", "any value, to run the whole corpus through the reference");
    for (const char* backend : {"fortran", "ada", "zig"})
        for (const cf::Result& r : conform(backend)) std::cout << backend << " " << r.case_id << ": " << cf::word(r.verdict) << " " << r.detail.substr(0, 300) << "\n";
});

CB_TEST("translate.proc_l2.what_has_no_faithful_form_is_declined_with_its_reason", [] {
    struct Case {
        pl::Dialect dialect;
        const char* lang;
        const char* name;
        const char* reason;
    };
    const Case cases[] = {{pl::Dialect::Fortran, "csharp", "Properties", "property"},   {pl::Dialect::Ada, "java", "Generics", "generic"},      {pl::Dialect::Zig, "java", "Interfaces", "Lambda"},
                          {pl::Dialect::Fortran, "java", "Exceptions", "inheritance"},      {pl::Dialect::Ada, "c", "pointers", "pointer"},      {pl::Dialect::Zig, "c", "structs", "struct"}};
    for (const Case& c : cases) {
        const Written w = write(c.dialect, c.lang, c.name);
        if (w.ok || w.why.find(c.reason) == std::string::npos)
            cb::testing::record_failure(__FILE__, __LINE__, std::string(c.name) + ": expected a refusal mentioning '" + c.reason + "', got " + (w.ok ? "a program" : "'" + w.why + "'"));
    }
});

// CB_PROC_FREEZE=<construct> makes that program's L2 and reference again from its source (what `translate conform --freeze` does).
CB_TEST("translate.proc_l2.freeze_a_program", [] {
    const std::string construct = cb::testing::opt_in("CB_PROC_FREEZE", "the construct to freeze");
    const cf::Corpus corpus = cf::Corpus::load(cf::Corpus::default_root(environment().config));
    for (const cf::Case& c : corpus.cases)
        if (c.construct == construct) std::cout << c.id << ": " << cf::freeze(environment(), corpus, c) << "\n";
});

// The procedural C program of the corpus (static functions and variables, recursion, loops with break, a switch, int and long) and the Java one with arrays, written in each dialect, held to golden text.
CB_TEST("translate.proc_l2.a_procedural_program_is_written_and_held_to_golden_text", [] {
    struct Program {
        const char* lang;
        const char* name;
        const char* golden;
    };
    for (const Program& pr : {Program{"c", "procedural", "procedural"}, Program{"java", "ArrayLoops", "arrays_basic"}, Program{"java", "StringsBasic", "strings_basic"}, Program{"java", "Recursion", "recursion"}, Program{"java", "Inheritance", "inheritance"}, Program{"java", "RecordsBasic", "records_basic"}, Program{"java", "InterfaceDefaultBasic", "interface_default_basic"}, Program{"java", "Globals", "globals"}, Program{"csharp", "EnumsBasic", "enums_basic_cs"}})
        for (const pl::Dialect d : {pl::Dialect::Fortran, pl::Dialect::Ada, pl::Dialect::Zig}) {
            const Written w = write(d, pr.lang, pr.name);
            if (!w.ok) {
                cb::testing::record_failure(__FILE__, __LINE__, std::string(dialect_name(d)) + ": declined: " + w.why);
                continue;
            }
            CB_CHECK_EQ(w.text, cb::fs::read_text(cb::testing::data_path(std::string("translate/testdata/proc/") + pr.golden + "." + dialect_name(d) + ".txt")));
        }
});

// Floating-point numbers in Zig, Ada and Fortran (Java's layout, through a helper) and arrays of objects.
CB_TEST("translate.proc_l2.floating_point_text_and_arrays_of_objects", [] {
    for (const auto& [d, f, a] : {std::tuple{pl::Dialect::Zig, "cb_jfloat(", "[]*Obj_"}, std::tuple{pl::Dialect::Ada, "Cb_Jfloat (", "Arr_Ref_"}, std::tuple{pl::Dialect::Fortran, "cb_jfloat(", "type(Ref_Obj_"}}) {
        const Written w = write(d, "java", "VirtualDispatch");
        if (!w.ok || w.text.find(f) == std::string::npos || w.text.find(a) == std::string::npos)
            cb::testing::record_failure(__FILE__, __LINE__, w.ok ? std::string(dialect_name(d)) + ": VirtualDispatch: no float helper or no array of objects" : std::string(dialect_name(d)) + ": VirtualDispatch: declined: " + w.why);
    }
});

// C# structs and `ref` parameters in Zig: a struct is a record copied on assignment; a ref parameter is a pointer.
CB_TEST("translate.proc_l2.zig_writes_structs_by_value_and_ref_parameters", [] {
    const Written a = write(pl::Dialect::Zig, "csharp", "StructsBasic");
    const Written b = write(pl::Dialect::Zig, "csharp", "StructsByValue");
    if (!a.ok || a.text.find("const Program_Point = struct") == std::string::npos && a.text.find("= struct {") == std::string::npos)
        cb::testing::record_failure(__FILE__, __LINE__, a.ok ? "StructsBasic: no struct" : "StructsBasic: declined: " + a.why);
    if (!b.ok || b.text.find(": *") == std::string::npos) cb::testing::record_failure(__FILE__, __LINE__, b.ok ? "StructsByValue: no pointer parameter" : "StructsByValue: declined: " + b.why);
});

// C# structs and `ref` parameters in Ada: a struct is a record (Ada copies it on assignment); a method and a ref parameter take it `in out`.
CB_TEST("translate.proc_l2.ada_writes_structs_by_value_and_ref_parameters", [] {
    const Written a = write(pl::Dialect::Ada, "csharp", "StructsBasic");
    const Written b = write(pl::Dialect::Ada, "csharp", "StructsByValue");
    if (!a.ok || a.text.find(" is record") == std::string::npos || a.text.find("Self : in out Point") == std::string::npos)
        cb::testing::record_failure(__FILE__, __LINE__, a.ok ? "StructsBasic: no record or no in out receiver" : "StructsBasic: declined: " + a.why);
    if (!b.ok || b.text.find("p : in out Pt") == std::string::npos) cb::testing::record_failure(__FILE__, __LINE__, b.ok ? "StructsByValue: no in out parameter" : "StructsByValue: declined: " + b.why);
});

// A Java enum is a class of the program: its constants are made when the program starts, each with a name and an ordinal, `values()` is an array of them, a switch is over the ordinal.
CB_TEST("translate.proc_l2.enums_are_classes_with_a_name_and_an_ordinal", [] {
    for (const pl::Dialect d : {pl::Dialect::Fortran, pl::Dialect::Ada, pl::Dialect::Zig}) {
        const Written w = write(d, "java", "EnumsBasic");
        if (!w.ok || w.text.find("_values") == std::string::npos || w.text.find("cb_ordinal") == std::string::npos)
            cb::testing::record_failure(__FILE__, __LINE__, w.ok ? std::string(dialect_name(d)) + ": EnumsBasic: no values array or no ordinal" : std::string(dialect_name(d)) + ": EnumsBasic: declined: " + w.why);
    }
    const Written c = write(pl::Dialect::Zig, "java", "Enums");   // (a constant with a body of its own is declined)
    if (c.ok || c.why.find("body") == std::string::npos) cb::testing::record_failure(__FILE__, __LINE__, "Enums: expected a refusal mentioning the constant's body");
});
