// cb-unity: alone (test helpers named for this module)
// Tests of the Scala back end (scala_l2): Java programs written as Scala, held to golden text and, where scalac is installed (toolchains/scala, CB_SCALAC or the PATH), built and run beside the
// reference. A program the back end cannot write is declined with its reason.
#include "translate/backends/scala_l2.hpp"

#include <iostream>

#include "base/config.hpp"
#include "core/env.hpp"
#include "core/fs.hpp"
#include "core/process.hpp"
#include "translate/frontends/java/jar.hpp"
#include "translate/dotnet/judge.hpp"
#include "translate/program_judge.hpp"
#include "core/json.hpp"
#include "core/testing.hpp"
#include "core/testing_work.hpp"
#include "core/text.hpp"
#include "core/tools.hpp"
#include "conform/conform.hpp"
#include "l2/l2.hpp"
#include "translate/registry.hpp"

namespace {

namespace sl = cb::translate::backends::scala_l2;
namespace sir = cb::translate::ir;
namespace stdfs = std::filesystem;

stdfs::path st_data(const std::string& relative) { return cb::testing::data_path("translate/testdata/" + relative); }

std::vector<sir::Node*> st_units(cb::Arena& arena, const std::string& name) {
    std::vector<sir::Node*> units;
    const stdfs::path dir = st_data("cpp03/" + name + "/units");
    for (std::size_t i = 0;; ++i) {
        const stdfs::path file = dir / (std::to_string(i) + ".json");
        if (!stdfs::exists(file)) break;
        units.push_back(cb::translate::l2::from_json(arena, cb::json::load(file)));
    }
    return units;
}

std::vector<sir::Node*> st_own_units(cb::Arena& arena, const std::string& name) {
    std::vector<sir::Node*> units;
    const cb::Json docs = cb::json::load(st_data("c_java/" + name + "/units.l2.json"));
    for (const cb::Json& doc : docs) units.push_back(cb::translate::l2::from_json(arena, doc));
    return units;
}

// The program as one text, each file under a line `// ==== path ====`; or "declined: why".
std::string st_text(std::vector<sir::Node*>& units) {
    try {
        std::string text;
        for (const sl::File& f : sl::files(units)) text += "// ==== " + f.path + " ====\n" + f.text;
        return text;
    } catch (const sl::Decline& d) {
        return std::string("declined: ") + d.what() + "\n";
    }
}

void st_golden(const std::string& name, std::vector<sir::Node*> units) {
    const std::string got = st_text(units);
    if (const auto out = cb::env::get("CB_SCALA_OUT")) cb::fs::write_text(cb::fs::from_text(*out) / (name + ".scala.txt"), got);
    const stdfs::path golden = st_data("scala/" + name + ".scala.txt");
    CB_CHECK(stdfs::exists(golden));
    if (!stdfs::exists(golden)) return;
    CB_CHECK_EQ(got, cb::text::replace_all(cb::fs::read_text(golden), "\r\n", "\n"));
}

// The restated L2 of a C# program of the corpus, frozen once (CB_KOTLIN_FREEZE=1 makes it with the .NET SDK) so the tests need no SDK.
std::vector<sir::Node*> st_frozen(cb::Arena& arena, const std::string& name, const char*) {
    const stdfs::path frozen = st_data("kotlin/" + name + ".l2.json");
    std::vector<sir::Node*> units;
    const cb::Json docs = cb::json::load(frozen);
    for (const cb::Json& doc : docs) units.push_back(cb::translate::l2::from_json(arena, doc));
    return units;
}

namespace dj = cb::translate::program_judge;
namespace dotnet_judge = cb::translate::dotnet::judge;

// A C# program of the corpus, restated as Java (rules/csharp_java), written as Scala, built with scalac, run on the JVM and compared with the C# run. "" when they agree (or when
// scalac, a JDK or the .NET SDK is missing), else why not (a refusal begins "declined").
std::string st_build_compare(const std::string& name, const char* source) {
    const auto scalac = cb::tools::find(cb::tools::Program::scalac);
    const auto java = cb::java::jar::find_java({});
    const auto sdk = cb::translate::dotnet::Sdk::find();
    if (!scalac || !java || !sdk) return "";
    cb::Arena arena;
    std::vector<sir::Node*> units = st_frozen(arena, name, source);
    std::vector<sl::File> files;
    try {
        files = sl::files(units);
    } catch (const sl::Decline& d) {
        return std::string("declined: ") + d.what();
    }
    const stdfs::path input = cb::testing::data_path(std::string("../tools/tests/translate/corpus/") + source);
    const stdfs::path work = cb::testing::work_path("translate-file-tests/scala-run-" + name);
    std::error_code ec;
    stdfs::remove_all(work, ec);
    cb::process::ProcessSpec build;
    build.argv = {cb::fs::to_text(*scalac), "-color:never", "-nowarn", "-d", cb::fs::to_text(work / "classes")};
    cb::fs::make_dirs(work / "classes");
    for (const sl::File& f : files) {
        cb::fs::write_text(work / "src" / cb::fs::from_text(f.path), f.text);
        build.argv.push_back(cb::fs::to_text(work / "src" / cb::fs::from_text(f.path)));
    }
    build.err = cb::process::Capture::Merge;
    build.timeout = std::chrono::seconds(600);
    const cb::process::ProcessResult built = cb::process::run(build);
    if (built.exit_code != 0) return "does not compile: " + dj::first_errors(std::string(cb::as_text(built.out)));
    std::string main;
    for (sir::Node* node : units) {
        const auto* unit = sir::get<sir::Unit>(node);
        for (sir::Node* type : unit->types)
            if (const auto* c = sir::get<sir::ClassDecl>(type))
                for (sir::Node* m : c->members)
                    if (const auto* d = sir::get<sir::MethodDecl>(m); d != nullptr && d->name == "main" && d->sym && d->sym->is_static && main.empty())
                        main = (unit->package && !unit->package->empty() ? *unit->package + "." : std::string()) + c->name.value_or("");
    }
    if (main.empty()) return "declined: no main to run";
    const stdfs::path lib = scalac->parent_path().parent_path() / "lib" / "scala.jar";
    cb::process::ProcessSpec run;
    run.argv = {cb::fs::to_text(*java), "-cp", cb::fs::to_text(work / "classes") + ";" + cb::fs::to_text(lib), main};
    run.timeout = std::chrono::seconds(60);
    const cb::process::ProcessResult ran = cb::process::run(run);
    dj::Run translation;
    translation.ok = true;
    translation.exit = ran.timed_out ? std::nullopt : std::optional<std::uint32_t>(ran.exit_code);
    translation.out = std::string(cb::as_text(ran.out));
    translation.err = std::string(cb::as_text(ran.err));
    const dj::Run original = dotnet_judge::csharp(dotnet_judge::CSharpToolchain::of(*sdk), {input}, work / "cs");
    const dj::Judgement j = dj::compare(original, translation);
    stdfs::remove_all(work, ec);
    return j.verdict == dj::Verdict::Equivalent ? std::string() : std::string(dj::word(j.verdict)) + ": " + j.detail;
}

// The program built and run: it agrees with the C# program, or it is refused with a reason (never wrong, never rejected by scalac).
void st_agrees_or_declined(const std::string& name, const char* source) {
    const std::string why = st_build_compare(name, source);
    std::cerr << name << " as Scala: " << (why.empty() ? std::string("agrees") : why.substr(0, 1200)) << std::endl;
    CB_CHECK(why.empty() || why.starts_with("declined"));
}

}  // namespace

CB_TEST("translate.scala_l2.control", [] {
    cb::Arena arena;
    st_golden("control", st_frozen(arena, "control", "csharp_java/Control.cs"));
});
CB_TEST("translate.scala_l2.numbers", [] {
    cb::Arena arena;
    st_golden("numbers", st_frozen(arena, "numbers", "csharp_java/Numbers.cs"));
});
CB_TEST("translate.scala_l2.text", [] {
    cb::Arena arena;
    st_golden("text", st_frozen(arena, "text", "csharp_java/Text.cs"));
});
CB_TEST("translate.scala_l2.errors", [] {
    cb::Arena arena;
    st_golden("errors", st_frozen(arena, "errors", "csharp_java/Errors.cs"));
});
CB_TEST("translate.scala_l2.shapes", [] {
    cb::Arena arena;
    st_golden("shapes", st_frozen(arena, "shapes", "csharp/Shapes.cs"));
});

CB_TEST("translate.scala_l2.the_csharp_programs_are_built_with_scalac_and_agree", [] {
    st_agrees_or_declined("control", "csharp_java/Control.cs");
    st_agrees_or_declined("numbers", "csharp_java/Numbers.cs");
    st_agrees_or_declined("text", "csharp_java/Text.cs");
    st_agrees_or_declined("errors", "csharp_java/Errors.cs");
    st_agrees_or_declined("shapes", "csharp/Shapes.cs");
});

CB_TEST("translate.scala_l2.bank", [] {
    cb::Arena arena;
    st_golden("bank", st_units(arena, "bank"));
});
CB_TEST("translate.scala_l2.calc", [] {
    cb::Arena arena;
    st_golden("calc", st_units(arena, "calc"));
});
CB_TEST("translate.scala_l2.zoo", [] {
    cb::Arena arena;
    st_golden("zoo", st_own_units(arena, "zoo"));
});
CB_TEST("translate.scala_l2.names", [] {
    cb::Arena arena;
    st_golden("names", st_own_units(arena, "names"));
});
CB_TEST("translate.scala_l2.mix", [] {
    cb::Arena arena;
    st_golden("mix", st_own_units(arena, "mix"));
});

CB_TEST("translate.scala_l2.scalac_is_looked_for_where_it_is_said_to_be", [] {
    const cb::fs::ScopedEnv env("CB_SCALAC", std::optional<std::string>("C:/no/such/scalac.bat"));
    const auto found = cb::tools::find(cb::tools::Program::scalac);
    CB_CHECK(!found || *found != stdfs::path("C:/no/such/scalac.bat"));
});

// The conformance suite's rows, where scalac is installed (CB_SCALAC, the PATH, or toolchains/scala): every Java and C# program written as Scala, built and run beside the
// reference. None may be wrong or fail to compile (what the back end cannot write is refused with its reason).
CB_TEST("translate.scala_l2.the_conformance_suite_has_rows", [] {
    namespace cf = cb::translate::conform;
    if (!cb::tools::find(cb::tools::Program::scalac)) throw cb::testing::Skipped("needs scalac");
    for (const char* tool : {"jdk", "dotnet"})
        if (const std::string missing = cf::missing_tool(tool); !missing.empty()) throw cb::testing::Skipped("needs " + missing);
    const cf::Environment environment{cb::config::Config::load(cb::testing::data_path(".."))};
    const cf::Corpus corpus = cf::Corpus::load(cf::Corpus::default_root(environment.config));
    cf::Options options;
    options.backends = {"scala"};
    options.jobs = 2;
    options.refresh = true;
    options.work = cb::testing::work_path("translate-file-tests/conform-scala");
    const std::vector<cf::Result> results = cf::run(environment, corpus, cb::translate::registry::standard(), options);
    std::size_t agrees = 0, total = 0;
    for (const cf::Result& r : results) {
        ++total;
        if (r.verdict != cf::Verdict::Agrees) std::cerr << r.case_id << " -> scala: " << cf::word(r.verdict) << " " << r.detail.substr(0, 400) << std::endl;
        CB_CHECK(r.verdict == cf::Verdict::Agrees || r.verdict == cf::Verdict::Refused || r.verdict == cf::Verdict::NotWired);
        if (r.verdict == cf::Verdict::Agrees) ++agrees;
    }
    std::cerr << "Scala: " << agrees << " of " << total << " agree" << std::endl;
    CB_CHECK(agrees > 0);
});
