// cb-unity: alone
// Tests of the Object Pascal back end for class-shaped L2 (pascal_l2): the frozen L2 of the conformance corpus's Java, C# and C programs, written as Pascal.
// What it writes is held to golden text (testdata/pascal/<Case>.pas) -- no Pascal compiler is needed, and none is run here; the conformance suite
// (`translate conform --backends pascal`) builds and runs the same output where Free Pascal is installed. What it declines is held to the reason.
//
// CB_PASCAL_DUMP=<folder> writes what each corpus program becomes (or "declined: <reason>") to <folder>/<case>.txt, and checks nothing: how the goldens are made.
#include "translate/backends/pascal_l2.hpp"

#include <set>

#include "core/arena.hpp"
#include "core/fs.hpp"
#include "core/json.hpp"
#include "core/testing.hpp"
#include "core/text.hpp"
#include "translate/l2.hpp"
#include "translate/rules/c_csharp.hpp"

namespace {

namespace pl = cb::translate::backends::pascal_l2;
namespace l2ir = cb::translate::ir;
namespace stdfs = std::filesystem;
using cb::Json;

stdfs::path conform(const std::string& lang, const std::string& name) { return cb::testing::data_path("translate/testdata/conform/" + lang + "/" + name + ".l2.json"); }
stdfs::path golden(const std::string& name) { return cb::testing::data_path("translate/testdata/pascal/" + name); }

std::vector<l2ir::Node*> units_of(cb::Arena& arena, const std::string& lang, const std::string& name) {
    std::vector<l2ir::Node*> units;
    for (const Json& doc : cb::json::load(conform(lang, name))) units.push_back(cb::translate::l2::from_json(arena, doc));
    return units;
}

struct Written {
    bool ok = false;
    std::string why;     // when declined
    std::string text;    // every file, each under a "==== path" line
};

Written write(const std::string& lang, const std::string& name) {
    cb::Arena arena;
    std::vector<l2ir::Node*> units = units_of(arena, lang, name);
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
        for (const pl::File& f : pl::files(units)) w.text += "==== " + f.path + "\n" + f.text;
        w.ok = true;
    } catch (const pl::Decline& d) {
        w.why = d.what();
    }
    return w;
}

}  // namespace

CB_TEST("translate.pascal_l2.dump_the_corpus", [] {
    const auto dir = cb::fs::get_env("CB_PASCAL_DUMP");
    if (!dir) return;
    cb::fs::make_dirs(cb::fs::from_text(*dir));
    for (const Json& c : cb::json::load(cb::testing::data_path("translate/testdata/conform/index.json"))) {
        const std::string lang = c["lang"], name = c["name"];
        const Written w = write(lang, name);
        cb::fs::write_text(cb::fs::from_text(*dir) / (lang + "_" + name + ".txt"), w.ok ? w.text : "declined: " + w.why + "\n");
    }
});

CB_TEST("translate.pascal_l2.the_programs_it_writes_are_the_goldens", [] {
    const std::pair<const char*, const char*> cases[] = {{"java", "Inheritance"}, {"java", "Recursion"}, {"csharp", "NestedStatic"}, {"csharp", "StructsByValue"}, {"csharp", "VirtualNew"}};
    for (const auto& [lang, name] : cases) {
        const Written w = write(lang, name);
        const std::string path = std::string(lang) + "_" + name + ".pas.txt";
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

CB_TEST("translate.pascal_l2.what_has_no_faithful_form_is_declined_with_its_reason", [] {
    struct Case {
        const char* lang;
        const char* name;
        const char* reason;   // a part of the reason it must give
    };
    const Case cases[] = {{"java", "Generics", "generic"},
                          {"java", "Lambdas", "has no Pascal form"},
                          {"java", "Records", "record"},
                          {"java", "Enums", "constants with data"},
                          {"java", "ArraysMulti", "dimensions"},
                          {"java", "LabelledLoops", "Labeled"},
                          {"java", "Varargs", "variable number"},
                          {"java", "Interfaces", "default method"},
                          {"java", "FloatingPoint", "floating-point"},
                          {"java", "SwitchFallthrough", "falls through"},
                          {"java", "IntegerWidths", "signed shift"},
                          {"csharp", "OperatorOverloading", "pattern variable"},
                          {"csharp", "Delegates", "delegate"},
                          {"csharp", "Properties", "indexer"},
                          {"c", "pointers", "pointer"}};
    for (const Case& c : cases) {
        const Written w = write(c.lang, c.name);
        if (w.ok || w.why.find(c.reason) == std::string::npos)
            cb::testing::record_failure(__FILE__, __LINE__, std::string(c.name) + ": expected a refusal mentioning '" + c.reason + "', got " + (w.ok ? "a program" : "'" + w.why + "'"));
    }
});

CB_TEST("translate.pascal_l2.the_unit_has_the_shape_of_pascal", [] {
    const Written w = write("java", "Inheritance");
    CB_CHECK(w.ok);
    const auto has = [&](const char* part) { return w.text.find(part) != std::string::npos; };
    CB_CHECK(has("{$mode delphi}"));
    CB_CHECK(has("{$modeswitch advancedrecords}"));
    CB_CHECK(has("\nunit Prog;\n"));
    CB_CHECK(has("\ninterface\n"));
    CB_CHECK(has("\nimplementation\n"));
    CB_CHECK(has("TInheritance_Bird = class(TInheritance_Animal)"));
    CB_CHECK(has("function describe: string; override;"));
    CB_CHECK(has("inherited Create(name);"));
    CB_CHECK(has("==== Main.lpr"));
    CB_CHECK(has("TInheritance.main(nil);"));
});
