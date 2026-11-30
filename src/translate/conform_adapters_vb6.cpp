// translate/conform_adapters_vb6.cpp -- the adapters of the programs written as Visual Basic 6 (backends/vb6_l2): C# as it is, C through the rule set c.
// One program of the suite, written, built with VB6.EXE (/make) and run. Not proved here: there is no VB6 on this computer, so the suite reports `skipped`.
#include <format>
#include <optional>

#include "core/fs.hpp"
#include "core/process.hpp"
#include "core/text.hpp"
#include "translate/backends/vb6_l2.hpp"
#include "translate/conform_internal.hpp"
#include "translate/dotnet/judge.hpp"
#include "translate/rules/c_csharp.hpp"

namespace cb::translate::conform {

namespace stdfs = std::filesystem;
namespace dj = cb::translate::dotnet::judge;

namespace {

Outcome c6_run(Job& job, std::span<ir::Node* const> units) {
    std::vector<backends::vb6_l2::File> files;
    try {
        files = backends::vb6_l2::files(units);
    } catch (const backends::vb6_l2::Decline& d) {
        return {Verdict::Refused, std::string("declined: ") + d.what()};
    }
    const auto vb6 = backends::vb6_l2::find_vb6();
    if (!vb6) return {Verdict::Skipped, "needs Visual Basic 6 (VB6.EXE), which is not on this computer"};
    const stdfs::path folder = job.work / "vb6";
    fs::make_dirs(folder / "out");
    for (const backends::vb6_l2::File& f : files) fs::write_text(folder / fs::from_text(f.path), f.text);
    process::ProcessSpec spec;
    spec.argv = {fs::to_text(*vb6), "/make", fs::to_text(folder / "Program.vbp"), "/outdir", fs::to_text(folder / "out"), "/out", fs::to_text(folder / "build.log")};
    spec.timeout = std::chrono::seconds(300);
    const process::ProcessResult built = process::run(spec);
    if (!stdfs::exists(folder / "out" / "Program.exe")) {
        std::string log;
        try {
            log = fs::read_text(folder / "build.log");
        } catch (const std::exception&) {
        }
        return {Verdict::NoCompile, dj::first_errors(log.empty() ? std::string(as_text(built.out)) : log)};
    }
    return job.compare(run_executable(folder / "out" / "Program.exe", {}));
}

}  // namespace

Outcome ca_csharp_vb6(Job& job) { return c6_run(job, job.units); }

Outcome ca_c_vb6(Job& job) {
    rules::c_csharp::Result r = rules::c_csharp::lower(job.arena, job.units);
    if (!r.declined.empty()) return {Verdict::Refused, "declined: " + text::join(r.declined, "; ")};
    return c6_run(job, r.units);
}

}  // namespace cb::translate::conform
