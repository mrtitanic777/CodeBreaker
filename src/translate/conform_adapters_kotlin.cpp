// cb-unity: alone
// translate/conform_adapters_kotlin.cpp -- the adapters of the programs written as Kotlin (backends/kotlin_l2): Java as it is, C# through the rule set csharp (rules/csharp_java).
// One program of the suite, written, built with kotlinc where the computer has it (CB_KOTLINC or the PATH) and run on the JVM; without kotlinc it is skipped, and the proof is
// the golden text (translate.kotlin_l2).
#include "core/env.hpp"
#include "core/fs.hpp"
#include "core/process.hpp"
#include "core/text.hpp"
#include "java/jar.hpp"
#include "translate/backends/kotlin_l2.hpp"
#include "translate/conform_internal.hpp"
#include "translate/dotnet/judge.hpp"
#include "translate/rules/csharp_java.hpp"

namespace cb::translate::conform {

namespace stdfs = std::filesystem;
namespace dj = cb::translate::dotnet::judge;

namespace {

Outcome ck_run(Job& job, std::span<ir::Node* const> units) {
    std::vector<backends::kotlin_l2::File> files;
    try {
        files = backends::kotlin_l2::files(units);
    } catch (const backends::kotlin_l2::Decline& d) {
        return {Verdict::Refused, std::string("declined: ") + d.what()};
    }
    const auto kotlinc = backends::kotlin_l2::find_kotlinc();
    const auto java = java::jar::find_java({});
    if (!kotlinc || !java) return {Verdict::Skipped, "needs kotlinc (CB_KOTLINC or the PATH) and a JDK"};
    const stdfs::path folder = job.work / "kotlin";
    fs::make_dirs(folder);
    process::ProcessSpec build;
    build.argv = {fs::to_text(*kotlinc), "-nowarn", "-include-runtime", "-d", fs::to_text(folder / "program.jar")};
    for (const backends::kotlin_l2::File& f : files) {
        fs::write_text(folder / "src" / fs::from_text(f.path), f.text);
        if (const auto keep = env::get("CB_KEEP_SRC")) fs::write_text(fs::from_text(*keep) / "kotlin" / job.program.id / fs::from_text(f.path), f.text);
        build.argv.push_back(fs::to_text(folder / "src" / fs::from_text(f.path)));
    }
    build.err = process::Capture::Merge;
    build.timeout = std::chrono::seconds(600);
    const process::ProcessResult built = process::run(build);
    if (built.exit_code != 0) return {Verdict::NoCompile, dj::first_errors(std::string(as_text(built.out)))};
    process::ProcessSpec run;
    run.argv = {fs::to_text(*java), "-cp", fs::to_text(folder / "program.jar"), "MainKt"};
    run.timeout = std::chrono::seconds(60);
    const process::ProcessResult ran = process::run(run);
    dj::Run out;
    out.ok = true;
    out.exit = ran.timed_out ? std::nullopt : std::optional<std::uint32_t>(ran.exit_code);
    out.out = std::string(as_text(ran.out));
    out.err = std::string(as_text(ran.err));
    return job.compare(out);
}

}  // namespace

Outcome ca_java_kotlin(Job& job) { return ck_run(job, job.units); }

Outcome ca_csharp_kotlin(Job& job) {
    rules::csharp_java::Result r = rules::csharp_java::lower(job.arena, job.units);
    if (!r.declined.empty()) return {Verdict::Refused, "declined: " + text::join(r.declined, "; ")};
    return ck_run(job, r.units);
}

}  // namespace cb::translate::conform
