// cb-unity: alone (test helpers named for this module)
// Tests of the Scala back end (scala_l2): Java programs written as Scala, held to golden text (scalac is not installed here: where CB_SCALAC or the PATH has it, the
// programs are also built and run beside the JVM's output). A program the back end cannot write is declined with its reason.
#include "translate/backends/scala_l2.hpp"

#include <iostream>

#include "base/config.hpp"
#include "core/fs.hpp"
#include "core/json.hpp"
#include "core/testing.hpp"
#include "core/text.hpp"
#include "translate/conform.hpp"
#include "translate/l2.hpp"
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
    if (const auto out = cb::fs::get_env("CB_SCALA_OUT")) cb::fs::write_text(cb::fs::from_text(*out) / (name + ".scala.txt"), got);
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
    const auto found = sl::find_scalac();
    CB_CHECK(!found || *found != stdfs::path("C:/no/such/scalac.bat"));
});

// The conformance suite's rows, where scalac is installed (CB_SCALAC, the PATH, or toolchains/scala): every Java and C# program written as Scala, built and run beside the
// reference. None may be wrong or fail to compile (what the back end cannot write is refused with its reason).
CB_TEST("translate.scala_l2.the_conformance_suite_has_rows", [] {
    namespace cf = cb::translate::conform;
    if (!sl::find_scalac()) return;
    for (const char* tool : {"jdk", "dotnet"})
        if (!cf::missing_tool(tool).empty()) return;
    const cf::Environment environment{cb::config::Config::load(cb::testing::data_path(".."))};
    const cf::Corpus corpus = cf::Corpus::load(cf::Corpus::default_root(environment.config));
    cf::Options options;
    options.backends = {"scala"};
    options.jobs = 2;
    options.refresh = true;
    options.work = cb::testing::data_path("../work/translate-file-tests/conform-scala");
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
