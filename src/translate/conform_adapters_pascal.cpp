// translate/conform_adapters_pascal.cpp -- the adapters of the programs written as Object Pascal (backends/pascal_l2): Java and C# as they are, C through the rule set c.
// One program of the suite, written, built with Free Pascal in Delphi mode and run.
#include <format>
#include <optional>

#include "core/fs.hpp"
#include "core/process.hpp"
#include "core/text.hpp"
#include "translate/backends/pascal_l2.hpp"
#include "translate/conform_internal.hpp"
#include "translate/dotnet/judge.hpp"
#include "translate/rules/c_csharp.hpp"

namespace cb::translate::conform {

namespace stdfs = std::filesystem;
namespace dj = cb::translate::dotnet::judge;

namespace {

// The units written as Pascal, built and run; a Decline is a refusal with its reason, a compile error is NoCompile.
Outcome cp_run(Job& job, std::span<ir::Node* const> units) {
    std::vector<backends::pascal_l2::File> files;
    try {
        files = backends::pascal_l2::files(units);
    } catch (const backends::pascal_l2::Decline& d) {
        return {Verdict::Refused, std::string("declined: ") + d.what()};
    }
    const auto fpc = backends::pascal_l2::find_fpc();
    if (!fpc) return {Verdict::Skipped, "needs Free Pascal (fpc.exe), which is not on this computer"};
    const stdfs::path folder = job.work / "pascal";
    fs::make_dirs(folder / "obj");
    fs::make_dirs(folder / "out");
    bool has_main = false;
    for (const backends::pascal_l2::File& f : files) {
        fs::write_text(folder / fs::from_text(f.path), f.text);
        has_main = has_main || f.path == "Main.lpr";
    }
    if (!has_main) return {Verdict::Refused, "no main to run"};
    process::ProcessSpec spec;
    spec.argv = {fs::to_text(*fpc)};
    for (const std::string& a : backends::pascal_l2::compile_arguments()) spec.argv.push_back(a);
    spec.cwd = folder;
    spec.err = process::Capture::Merge;
    spec.timeout = std::chrono::seconds(300);
    const process::ProcessResult built = process::run(spec);
    if (built.exit_code != 0) return {Verdict::NoCompile, dj::first_errors(std::string(as_text(built.out)))};
    return job.compare(run_executable(folder / "out" / "Main.exe", {}));
}

}  // namespace

Outcome ca_java_pascal(Job& job) { return cp_run(job, job.units); }

Outcome ca_csharp_pascal(Job& job) { return cp_run(job, job.units); }

Outcome ca_c_pascal(Job& job) {
    rules::c_csharp::Result r = rules::c_csharp::lower(job.arena, job.units);
    if (!r.declined.empty()) return {Verdict::Refused, "declined: " + text::join(r.declined, "; ")};
    return cp_run(job, r.units);
}

}  // namespace cb::translate::conform
