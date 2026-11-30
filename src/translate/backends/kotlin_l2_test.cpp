// cb-unity: alone (test helpers named for this module)
// Tests of the Kotlin back end (kotlin_l2): Java programs written as Kotlin, held to golden text (kotlinc is not installed here: where CB_KOTLINC or the PATH has it, the
// programs are also built and run beside the JVM's output). A program the back end cannot write is declined with its reason.
#include "translate/backends/kotlin_l2.hpp"

#include <iostream>

#include "base/config.hpp"
#include "core/fs.hpp"
#include "core/json.hpp"
#include "core/testing.hpp"
#include "core/text.hpp"
#include "translate/dotnet/pairs.hpp"
#include "translate/frontends/csharp/frontend.hpp"
#include "translate/conform.hpp"
#include "translate/l2.hpp"
#include "translate/registry.hpp"
#include "translate/rules/csharp_java.hpp"

namespace {

namespace kl = cb::translate::backends::kotlin_l2;
namespace kir = cb::translate::ir;
namespace stdfs = std::filesystem;

stdfs::path kt_data(const std::string& relative) { return cb::testing::data_path("translate/testdata/" + relative); }

std::vector<kir::Node*> kt_units(cb::Arena& arena, const std::string& name) {
    std::vector<kir::Node*> units;
    const stdfs::path dir = kt_data("cpp03/" + name + "/units");
    for (std::size_t i = 0;; ++i) {
        const stdfs::path file = dir / (std::to_string(i) + ".json");
        if (!stdfs::exists(file)) break;
        units.push_back(cb::translate::l2::from_json(arena, cb::json::load(file)));
    }
    return units;
}

std::vector<kir::Node*> kt_own_units(cb::Arena& arena, const std::string& name) {
    std::vector<kir::Node*> units;
    const cb::Json docs = cb::json::load(kt_data("c_java/" + name + "/units.l2.json"));
    for (const cb::Json& doc : docs) units.push_back(cb::translate::l2::from_json(arena, doc));
    return units;
}

// The program as one text, each file under a line `// ==== path ====`; or "declined: why".
std::string kt_text(std::vector<kir::Node*>& units) {
    try {
        std::string text;
        for (const kl::File& f : kl::files(units)) text += "// ==== " + f.path + " ====\n" + f.text;
        return text;
    } catch (const kl::Decline& d) {
        return std::string("declined: ") + d.what() + "\n";
    }
}

void kt_golden(const std::string& name, std::vector<kir::Node*> units) {
    const std::string got = kt_text(units);
    if (const auto out = cb::fs::get_env("CB_KOTLIN_OUT")) cb::fs::write_text(cb::fs::from_text(*out) / (name + ".kt.txt"), got);
    const stdfs::path golden = kt_data("kotlin/" + name + ".kt.txt");
    CB_CHECK(stdfs::exists(golden));
    if (!stdfs::exists(golden)) return;
    CB_CHECK_EQ(got, cb::text::replace_all(cb::fs::read_text(golden), "\r\n", "\n"));
}

// The restated L2 of a C# program of the corpus, frozen once (CB_KOTLIN_FREEZE=1 makes it with the .NET SDK) so the tests need no SDK.
std::vector<kir::Node*> kt_frozen(cb::Arena& arena, const std::string& name, const char* source) {
    const stdfs::path frozen = kt_data("kotlin/" + name + ".l2.json");
    if (cb::fs::get_env("CB_KOTLIN_FREEZE") == std::optional<std::string>("1")) {
        const auto sdk = cb::translate::dotnet::Sdk::find();
        const cb::config::Config config = cb::config::Config::load(cb::testing::data_path(".."));
        const cb::translate::frontends::csharp::Frontend frontend(*sdk, config.checkout_root() / "config" / "translate" / "frontends" / "csharp" / "CsTreeDump.cs", config.state());
        cb::translate::dotnet::pairs::Pairs pairs{.sdk = *sdk, .csharp = frontend, .arena = arena};
        const auto program = pairs.units({cb::testing::data_path(std::string("../tests/translate/corpus/") + source)}, cb::testing::data_path("../work/kotlin-freeze/" + name));
        const auto lowered = cb::translate::rules::csharp_java::lower(arena, program.units);
        CB_CHECK(lowered.declined.empty());
        cb::Json docs = cb::Json::array();
        for (kir::Node* u : lowered.units) docs.push_back(cb::translate::l2::to_json(*u));
        cb::fs::write_text(frozen, cb::json::dump(docs, cb::json::Style::Pretty));
    }
    std::vector<kir::Node*> units;
    const cb::Json docs = cb::json::load(frozen);
    for (const cb::Json& doc : docs) units.push_back(cb::translate::l2::from_json(arena, doc));
    return units;
}

}  // namespace

CB_TEST("translate.kotlin_l2.control", [] {
    cb::Arena arena;
    kt_golden("control", kt_frozen(arena, "control", "csharp_java/Control.cs"));
});
CB_TEST("translate.kotlin_l2.numbers", [] {
    cb::Arena arena;
    kt_golden("numbers", kt_frozen(arena, "numbers", "csharp_java/Numbers.cs"));
});
CB_TEST("translate.kotlin_l2.text", [] {
    cb::Arena arena;
    kt_golden("text", kt_frozen(arena, "text", "csharp_java/Text.cs"));
});
CB_TEST("translate.kotlin_l2.errors", [] {
    cb::Arena arena;
    kt_golden("errors", kt_frozen(arena, "errors", "csharp_java/Errors.cs"));
});
CB_TEST("translate.kotlin_l2.shapes", [] {
    cb::Arena arena;
    kt_golden("shapes", kt_frozen(arena, "shapes", "csharp/Shapes.cs"));
});

CB_TEST("translate.kotlin_l2.bank", [] {
    cb::Arena arena;
    kt_golden("bank", kt_units(arena, "bank"));
});
CB_TEST("translate.kotlin_l2.calc", [] {
    cb::Arena arena;
    kt_golden("calc", kt_units(arena, "calc"));
});
CB_TEST("translate.kotlin_l2.zoo", [] {
    cb::Arena arena;
    kt_golden("zoo", kt_own_units(arena, "zoo"));
});
CB_TEST("translate.kotlin_l2.names", [] {
    cb::Arena arena;
    kt_golden("names", kt_own_units(arena, "names"));
});
CB_TEST("translate.kotlin_l2.mix", [] {
    cb::Arena arena;
    kt_golden("mix", kt_own_units(arena, "mix"));
});

CB_TEST("translate.kotlin_l2.kotlinc_is_looked_for_where_it_is_said_to_be", [] {
    const cb::fs::ScopedEnv env("CB_KOTLINC", std::optional<std::string>("C:/no/such/kotlinc.bat"));
    const auto found = kl::find_kotlinc();
    CB_CHECK(!found || *found != stdfs::path("C:/no/such/kotlinc.bat"));
});

// The conformance suite's rows, where kotlinc is installed (CB_KOTLINC, the PATH, or toolchains/kotlin): every Java and C# program written as Kotlin, built and run beside the
// reference. None may be wrong or fail to compile (what the back end cannot write is refused with its reason).
CB_TEST("translate.kotlin_l2.the_conformance_suite_has_rows", [] {
    namespace cf = cb::translate::conform;
    if (!kl::find_kotlinc()) return;
    for (const char* tool : {"jdk", "dotnet"})
        if (!cf::missing_tool(tool).empty()) return;
    const cf::Environment environment{cb::config::Config::load(cb::testing::data_path(".."))};
    const cf::Corpus corpus = cf::Corpus::load(cf::Corpus::default_root(environment.config));
    cf::Options options;
    options.backends = {"kotlin"};
    options.jobs = 2;
    options.refresh = true;
    options.work = cb::testing::data_path("../work/translate-file-tests/conform-kotlin");
    const std::vector<cf::Result> results = cf::run(environment, corpus, cb::translate::registry::standard(), options);
    std::size_t agrees = 0, total = 0;
    for (const cf::Result& r : results) {
        ++total;
        if (r.verdict != cf::Verdict::Agrees) std::cerr << r.case_id << " -> kotlin: " << cf::word(r.verdict) << " " << r.detail.substr(0, 400) << std::endl;
        CB_CHECK(r.verdict == cf::Verdict::Agrees || r.verdict == cf::Verdict::Refused || r.verdict == cf::Verdict::NotWired);
        if (r.verdict == cf::Verdict::Agrees) ++agrees;
    }
    std::cerr << "Kotlin: " << agrees << " of " << total << " agree" << std::endl;
    CB_CHECK(agrees > 0);
});
