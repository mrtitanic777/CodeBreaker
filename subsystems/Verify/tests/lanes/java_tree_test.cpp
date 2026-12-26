// Tests of the java lane as the tree judge's lane (java_tree.hpp), over the transpiler as the application assembles it
// (java/assembly) -- everything src has but the Java front end, which is javac's: the front end here serves the units recorded for
// the fixtures (testdata/javajudge/units.json).
//
//   * the dialect each back end asks for reaches the lane as an option (the flags, the label the transpiler is asked for), and
//     nothing else is touched: two judgements of two dialects in a row are each made in theirs;
//   * the nine fixture classes judged on each back end give, class by class,
//     the verdict, the gaps and the reason recorded in testdata/javajudge/verdicts.python.json. The host compiler and the JDK are needed; without them the test says so and passes nothing it did not check.

#include "verify/lanes/java_tree.hpp"

#include <nlohmann/json.hpp>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <set>

#include "core/arena.hpp"
#include "core/env.hpp"
#include "core/fs.hpp"
#include "core/json.hpp"
#include "core/process.hpp"
#include "core/testing.hpp"
#include "java/assembly.hpp"
#include "l2/l2.hpp"

namespace cb::verify::lanes {
namespace {

namespace stdfs = std::filesystem;
namespace ir = translate::ir;
namespace l2 = translate::l2;

bool jl_tool_runs(const char* tool, const char* flag) {
    try {
        return process::run({.argv = {tool, flag}}).ok();
    } catch (const ToolError&) {
        return false;
    }
}

JavaLane::Tools jl_tools() {
    JavaLane::Tools t;
    t.cxx = "g++";
    t.javac = "javac";
    t.java = "java";
    // (the java beside the javac: a 32-bit program started by name finds an old 32-bit Java in Windows' own folder first)
    if (const auto javac = fs::which("javac")) t.java = javac->parent_path() / ("java" + javac->extension().string());
    return t;
}

bool jl_have_tools() { return jl_tool_runs("g++", "--version") && jl_tool_runs("javac", "-version") && jl_tool_runs(fs::to_text(jl_tools().java).c_str(), "-version"); }

java::assembly::FrontEnd jl_front_end(const Json& units) {
    return [&units](Arena& arena, const stdfs::path&) {
        std::vector<ir::Node*> out;
        for (const Json& doc : units) out.push_back(l2::from_json(arena, doc));
        return out;
    };
}

CB_TEST("verify.java_tree.a_back_end_asks_for_its_dialect", [] {
    CB_CHECK(dialect_of(Backend::Cpp03).label == "C++03" && dialect_of(Backend::Cpp03).standard == "c++03");
    CB_CHECK(dialect_of(Backend::Cpp17).label == "C++17" && dialect_of(Backend::Cpp17).standard == "c++17");
    CB_CHECK((JavaLane::flags(dialect_of(Backend::Cpp17).standard) ==
              std::vector<std::string>{"-std=c++17", "-fsyntax-only", "-w"}));
});

CB_TEST("verify.java_tree.the_lane_is_given_the_dialect_it_converts_in", [] {
    fs::ScopedTempDir dir("cb_jj_lane");
    fs::write_text(dir.path() / "src" / "A.java", "public class A { }\n");
    std::vector<std::string> asked;
    JavaTreeLane lane([] { return JavaLane::Tools{}; }, [&](std::string_view label) {
        asked.emplace_back(label);
        return [](const stdfs::path&, const stdfs::path& out) {
            fs::write_text(out / "A.h", "class A { };\n");
            return java::transpile::Summary{};
        };
    });
    CB_CHECK((lane.prepare(dir.path() / "src", dir.path() / "w03", Backend::Cpp03) == std::vector<std::string>{"A"}));
    CB_CHECK((lane.prepare(dir.path() / "src", dir.path() / "w17", Backend::Cpp17) == std::vector<std::string>{"A"}));
    CB_CHECK((asked == std::vector<std::string>{"C++03", "C++17"}));
    CB_CHECK_EQ(lane.gaps("A"), std::size_t{0});
    CB_CHECK_THROWS_AS(UsageError, JavaTreeLane([] { return JavaLane::Tools{}; }, nullptr).judge("A"));
});

// The program in `folder` (src/, units.json, verdicts.python.json) judged on each back end and compared, class by class, with the
// verdict, the gaps and the reason recorded.
void jl_judge_against_golden(const stdfs::path& folder) {
    const Json units = json::load(folder / "units.json");
    const Json golden = json::load(folder / "verdicts.python.json");
    const stdfs::path src = folder / "src";
    java::assembly::Assembly assembly(java::JavaData(testing::data_path("../config/java")), jl_front_end(units));
    const bool times = env::flag("CB_JAVAJUDGE_TIMES");
    JavaTreeLane lane(jl_tools, [&](std::string_view label) {
        JavaLane::Convert convert = assembly.converter(std::string(label));
        if (!times) return convert;
        return JavaLane::Convert([convert](const stdfs::path& in, const stdfs::path& out) {
            const auto t0 = std::chrono::steady_clock::now();
            auto done = convert(in, out);
            std::fprintf(stderr, "        (transpile %.2fs)\n", std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count());
            return done;
        });
    });
    for (const Backend backend : {Backend::Cpp03, Backend::Cpp17}) {
        fs::ScopedTempDir work("cb_jj_judge");
        const auto started = std::chrono::steady_clock::now();
        const auto since = [&] { return std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count(); };
        translate::javajudge::TreeOptions options{.workers = 2};
        if (times) {   // (what the proof run reads: the time of each step)
            options.log = [&](std::string_view line) { std::fprintf(stderr, "%7.2fs %.*s\n", since(), static_cast<int>(line.size()), line.data()); };
        }
        const auto judged = translate::javajudge::judge_tree(lane, src, work.path(), backend, options);
        const Json& want = golden[std::string(backend_name(backend))];
        CB_CHECK_EQ(judged.size(), want.size());
        for (const auto& [name, j] : judged) {
            CB_CHECK(want.contains(name));
            if (!want.contains(name)) continue;
            const Json& w = want[name];
            CB_CHECK_EQ(std::string(word(j.verdict)), w["verdict"].get<std::string>());
            CB_CHECK_EQ(j.gaps, w["gaps"].get<std::size_t>());
            CB_CHECK_EQ(j.detail.substr(0, j.detail.find(':')), w["reason"].get<std::string>());
        }
    }
}

CB_TEST("verify.java_tree.fixtures_are_judged_as_recorded", [] {
    if (!jl_have_tools()) throw cb::testing::Skipped("needs a host g++ and a JDK");
    jl_judge_against_golden(testing::data_path("translate/testdata/javajudge"));
});

// More programs, made the same way and kept outside the checkout (the proof run's: CB_JAVAJUDGE_EXTRA is a folder of folders, each
// with src/, units.json and verdicts.python.json).
CB_TEST("verify.java_tree.more_programs_are_judged_as_recorded", [] {
    const std::string extra = testing::opt_in("CB_JAVAJUDGE_EXTRA", "the folder of extra Java programs");
    if (!jl_have_tools()) throw testing::Skipped("needs a host g++ and a JDK");
    for (const auto& entry : stdfs::directory_iterator(fs::from_text(extra))) {
        if (entry.is_directory()) jl_judge_against_golden(entry.path());
    }
});

}  // namespace
}  // namespace cb::verify::lanes
