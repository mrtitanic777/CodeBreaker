// Tests of the Java back end for class-shaped L2 (java_l2): the units of Java programs the front end lowered, written as Java again, compiled with javac and
// run, must print what the original printed (the JVM's own output, kept beside each program as its expected text).
#include "translate/backends/java_l2.hpp"

#include <chrono>

#include "core/env.hpp"
#include "core/fs.hpp"
#include "core/json.hpp"
#include "core/process.hpp"
#include "core/testing.hpp"
#include "core/text.hpp"
#include "translate/frontends/java/jar.hpp"
#include "l2/l2.hpp"

namespace {

namespace jl = cb::translate::backends::java_l2;
namespace l2ir = cb::translate::ir;   // (not "ir": in the unity build another test of this chunk names cb::java::ir so)
using cb::Json;
namespace stdfs = std::filesystem;

stdfs::path data(const std::string& relative) { return cb::testing::data_path("translate/testdata/" + relative); }

// the units of a corpus program (units/0.json ...)
std::vector<l2ir::Node*> corpus_units(cb::Arena& arena, const std::string& name) {
    std::vector<l2ir::Node*> units;
    const stdfs::path dir = data("cpp03/" + name + "/units");
    for (std::size_t i = 0;; ++i) {
        const stdfs::path file = dir / (std::to_string(i) + ".json");
        if (!stdfs::exists(file)) break;
        units.push_back(cb::translate::l2::from_json(arena, cb::json::load(file)));
    }
    CB_CHECK(!units.empty());
    return units;
}

std::vector<l2ir::Node*> own_units(cb::Arena& arena, const std::string& name) {
    std::vector<l2ir::Node*> units;
    const Json docs = cb::json::load(data("c_java/" + name + "/units.l2.json"));
    for (const Json& doc : docs) units.push_back(cb::translate::l2::from_json(arena, doc));
    return units;
}

// The class whose static main(String[]) runs: the first.
std::string main_class(const std::vector<l2ir::Node*>& units) {
    for (l2ir::Node* node : units) {
        const auto* unit = l2ir::get<l2ir::Unit>(node);
        for (l2ir::Node* type : unit->types) {
            const auto* cls = l2ir::get<l2ir::ClassDecl>(type);
            if (cls == nullptr || !cls->name) continue;
            for (l2ir::Node* member : cls->members) {
                const auto* m = l2ir::get<l2ir::MethodDecl>(member);
                if (m != nullptr && m->name == "main" && m->sym && m->sym->is_static && m->params.size() == 1)
                    return unit->package && !unit->package->empty() ? *unit->package + "." + *cls->name : *cls->name;
            }
        }
    }
    return {};
}

// Written, compiled with javac and run: what the program printed, or why not.
std::string run_written(const std::vector<jl::File>& files, const std::string& main) {
    const auto java = cb::java::jar::find_java({});
    if (!java) return "(no JDK)";
    const stdfs::path javac = java->parent_path() / (java->extension() == ".exe" ? "javac.exe" : "javac");
    if (!stdfs::is_regular_file(javac)) return "(no JDK)";
    cb::fs::ScopedTempDir dir;
    cb::process::ProcessSpec compile;
    compile.argv = {cb::fs::to_text(javac), "-nowarn", "-encoding", "UTF-8", "-d", cb::fs::to_text(dir.path() / "classes")};
    for (const jl::File& f : files) {
        const stdfs::path to = dir.path() / "src" / cb::fs::from_text(f.path);
        cb::fs::write_text(to, f.text);
        compile.argv.push_back(cb::fs::to_text(to));
    }
    if (const auto keep = cb::env::get("CB_JAVA_L2_KEEP")) {
        for (const jl::File& f : files) cb::fs::write_text(cb::fs::from_text(*keep) / cb::fs::from_text(f.path), f.text);
    }
    compile.err = cb::process::Capture::Merge;
    compile.timeout = std::chrono::seconds(300);
    const cb::process::ProcessResult compiled = cb::process::run(compile);
    if (compiled.exit_code != 0) return "does not compile: " + std::string(cb::text::sanitize_utf8(cb::as_text(compiled.out))).substr(0, 1500);
    cb::process::ProcessSpec run;
    run.argv = {cb::fs::to_text(*java), "-Dfile.encoding=UTF-8", "-Dstdout.encoding=UTF-8", "-cp", cb::fs::to_text(dir.path() / "classes"), main};
    run.timeout = std::chrono::seconds(120);
    const cb::process::ProcessResult ran = cb::process::run(run);
    return cb::text::replace_all(std::string(cb::text::sanitize_utf8(cb::as_text(ran.out))), "\r\n", "\n");
}

void check_runs(std::vector<l2ir::Node*> units, const std::string& expected_file) {
    std::vector<jl::File> files;
    try {
        files = jl::files(units);
    } catch (const jl::Decline& d) {
        cb::testing::count_check();
        cb::testing::record_failure(__FILE__, __LINE__, std::string("declined: ") + d.what());
        return;
    }
    const std::string got = run_written(files, main_class(units));
    if (got == "(no JDK)") return;
    CB_CHECK_EQ(got, cb::text::replace_all(cb::fs::read_text(data(expected_file)), "\r\n", "\n"));
}

}  // namespace

CB_TEST("translate.java_l2.runs.zoo", [] {
    cb::Arena arena;
    check_runs(own_units(arena, "zoo"), "c_java/zoo/expected.txt");
});
CB_TEST("translate.java_l2.runs.mix", [] {
    cb::Arena arena;
    check_runs(own_units(arena, "mix"), "c_java/mix/expected.txt");
});
CB_TEST("translate.java_l2.runs.names", [] {
    cb::Arena arena;
    check_runs(own_units(arena, "names"), "c_java/names/expected.txt");
});
CB_TEST("translate.java_l2.runs.bank", [] {
    cb::Arena arena;
    check_runs(corpus_units(arena, "bank"), "cpp17/bank.jvm.txt");
});
CB_TEST("translate.java_l2.runs.calc", [] {
    cb::Arena arena;
    check_runs(corpus_units(arena, "calc"), "cpp17/calc.jvm.txt");
});
CB_TEST("translate.java_l2.types", [] {
    CB_CHECK_EQ(jl::type_text(l2ir::i32_type()), "int");
    CB_CHECK_EQ(jl::type_text(l2ir::class_type("java.lang.String")), "String");
    CB_CHECK_EQ(jl::type_text(l2ir::array_of(l2ir::class_type("java.util.List", {l2ir::class_type("java.lang.Integer")}))), "java.util.List<Integer>[]");
    bool declined = false;
    try {
        (void)jl::type_text(l2ir::prim_type(l2ir::Prim::U32));
    } catch (const jl::Decline&) {
        declined = true;
    }
    CB_CHECK(declined);
});
