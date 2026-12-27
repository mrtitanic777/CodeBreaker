// cb-unity: alone (test helpers named for this module)
// Tests of the F# back end (fsharp_l2): C# programs written as F#, built with the SDK's fsc and run beside the C# program; and the conformance suite's rows.
#include "translate/backends/fsharp_l2.hpp"

#include <iostream>

#include "core/env.hpp"
#include "core/fs.hpp"
#include "core/testing.hpp"
#include "core/testing_work.hpp"
#include "core/text.hpp"
#include "translate/backends/fsharp_build.hpp"
#include "conform/conform.hpp"
#include "translate/dotnet/judge.hpp"
#include "translate/program_judge.hpp"
#include "conform/pairs.hpp"
#include "translate/frontends/csharp/frontend.hpp"
#include "translate/registry.hpp"

namespace {

namespace fl = cb::translate::backends::fsharp_l2;
namespace dj = cb::translate::program_judge;
namespace dotnet_judge = cb::translate::dotnet::judge;
namespace stdfs = std::filesystem;
namespace fir = cb::translate::ir;

// A C# file written as F#, built, run, and compared with the C# run. "" when they agree, else why not (a refusal begins "declined").
std::string fl_compare(const std::string& file) {
    const auto sdk = cb::translate::dotnet::Sdk::find();
    if (!sdk || !fl::available(*sdk)) return "";   // (no .NET SDK with F#)
    const stdfs::path input = cb::testing::data_path("../tools/tests/translate/corpus/" + file);
    const stdfs::path work = cb::testing::work_path("translate-file-tests/fsharp-" + input.stem().string());
    std::error_code ec;
    stdfs::remove_all(work, ec);
    cb::fs::make_dirs(work);
    const cb::config::Config config = cb::config::Config::load(cb::testing::data_path(".."));
    const cb::translate::frontends::csharp::Frontend frontend(*sdk, config.checkout_root() / "config" / "translate" / "frontends" / "csharp" / "CsTreeDump.cs", config.state());
    cb::Arena arena;
    cb::translate::pairs::Pairs pairs{.sdk = *sdk, .csharp = frontend, .arena = arena};
    cb::translate::frontends::csharp::Program program = pairs.units({input}, work / "front");
    if (!program.refused.empty()) return "declined by the front end";
    std::vector<cb::translate::backends::fsharp_l2::File> files;
    try {
        files = fl::files(program.units);
    } catch (const fl::Decline& d) {
        return std::string("declined: ") + d.what();
    }
    cb::fs::write_text(work / "fs" / "Program.fs", files.front().text);
    if (const auto keep = cb::env::get("CB_FSHARP_KEEP")) cb::fs::write_text(cb::fs::from_text(*keep) / (input.stem().string() + ".fs"), files.front().text);
    if (const auto error = fl::build(*sdk, work / "fs" / "Program.fs", work / "fs")) return "does not compile: " + *error;
    const cb::translate::dotnet::RunResult ran = sdk->run(work / "fs" / "Program.dll");
    const dj::Run original = dotnet_judge::csharp(dotnet_judge::CSharpToolchain::of(*sdk), {input}, work / "cs");
    dj::Run translation;
    translation.ok = true;
    translation.exit = ran.exit_code;
    translation.out = ran.out;
    translation.err = ran.err;
    const dj::Judgement j = dj::compare(original, translation);
    stdfs::remove_all(work, ec);
    return j.verdict == dj::Verdict::Equivalent ? std::string() : std::string(dj::word(j.verdict)) + ": " + j.detail;
}

void fl_agrees(const std::string& file) {
    const std::string why = fl_compare(file);
    if (!why.empty()) std::cerr << file << " as F#: " << why.substr(0, 1200) << std::endl;
    CB_CHECK(why.empty());
}

}  // namespace

CB_TEST("translate.fsharp_l2.control", [] { fl_agrees("csharp_java/Control.cs"); });
CB_TEST("translate.fsharp_l2.numbers", [] { fl_agrees("csharp_java/Numbers.cs"); });
CB_TEST("translate.fsharp_l2.text", [] { fl_agrees("csharp_java/Text.cs"); });
CB_TEST("translate.fsharp_l2.errors", [] { fl_agrees("csharp_java/Errors.cs"); });
CB_TEST("translate.fsharp_l2.shapes", [] { fl_agrees("csharp/Shapes.cs"); });

CB_TEST("translate.fsharp_l2.what_it_cannot_write_is_declined_with_the_reason", [] {
    const auto sdk = cb::translate::dotnet::Sdk::find();
    if (!sdk || !fl::available(*sdk)) return;
    const std::string why = fl_compare("csharp_java/Refused.cs");
    CB_CHECK(why.empty() || why.starts_with("declined"));   // (a struct is written now: the program agrees, or it is refused with its reason, never rejected by the compiler)
});

// The conformance suite's rows: none wrong, none that does not compile.
CB_TEST("translate.fsharp_l2.the_conformance_suite_has_rows", [] {
    namespace cf = cb::translate::conform;
    if (const std::string missing = cf::missing_tool("dotnet"); !missing.empty()) throw cb::testing::Skipped("needs " + missing);
    const auto sdk = cb::translate::dotnet::Sdk::find();
    if (!fl::available(*sdk)) throw cb::testing::Skipped("needs the F# compiler in the .NET SDK");
    const cf::Environment environment{cb::config::Config::load(cb::testing::data_path(".."))};
    const cf::Corpus corpus = cf::Corpus::load(cf::Corpus::default_root(environment.config));
    cf::Options options;
    options.backends = {"fsharp"};
    options.jobs = 4;
    options.refresh = true;
    options.work = cb::testing::work_path("translate-file-tests/conform-fsharp");
    const std::vector<cf::Result> results = cf::run(environment, corpus, cb::translate::registry::standard(), options);
    std::size_t agrees = 0, total = 0;
    for (const cf::Result& r : results) {
        if (r.lang == "java") continue;
        ++total;
        if (r.verdict != cf::Verdict::Agrees) std::cerr << r.case_id << " -> fsharp: " << cf::word(r.verdict) << " " << r.detail.substr(0, 300) << std::endl;
        CB_CHECK(r.verdict == cf::Verdict::Agrees || r.verdict == cf::Verdict::Refused || r.verdict == cf::Verdict::NotWired);
        if (r.verdict == cf::Verdict::Agrees) ++agrees;
    }
    std::cerr << "F#: " << agrees << " of " << total << " agree" << std::endl;
    CB_CHECK(agrees > 0);
});
