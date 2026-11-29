// translate/conform_adapters_swift.cpp -- the adapters of the programs written as Swift (backends/swift_l2): C# and Java as they are, C through the rule set c.
// One program of the suite, written, built with swiftc and run. Not proved here: there is no Swift toolchain on this computer, so the suite reports `skipped`.
#include <format>
#include <optional>

#include "core/fs.hpp"
#include "core/process.hpp"
#include "core/text.hpp"
#include "translate/backends/swift_l2.hpp"
#include "translate/conform_internal.hpp"
#include "translate/dotnet/judge.hpp"
#include "translate/rules/c_csharp.hpp"

namespace cb::translate::conform {

namespace stdfs = std::filesystem;
namespace dj = cb::translate::dotnet::judge;

namespace {

Outcome cs_run(Job& job, std::span<ir::Node* const> units) {
    std::vector<backends::swift_l2::File> files;
    try {
        files = backends::swift_l2::files(units);
    } catch (const backends::swift_l2::Decline& d) {
        return {Verdict::Refused, std::string("declined: ") + d.what()};
    }
    const auto swiftc = backends::swift_l2::find_swiftc();
    if (!swiftc) return {Verdict::Skipped, "needs Swift (swiftc.exe), which is not on this computer"};
    const stdfs::path folder = job.work / "swift";
    fs::make_dirs(folder);
    for (const backends::swift_l2::File& f : files) fs::write_text(folder / fs::from_text(f.path), f.text);
    process::ProcessSpec spec;
    spec.argv = {fs::to_text(*swiftc), "-O", fs::to_text(folder / "main.swift"), "-o", fs::to_text(folder / "Program.exe")};
    spec.err = process::Capture::Merge;
    spec.timeout = std::chrono::seconds(300);
    const process::ProcessResult built = process::run(spec);
    if (built.exit_code != 0) return {Verdict::NoCompile, dj::first_errors(std::string(as_text(built.out)))};
    return job.compare(run_executable(folder / "Program.exe", {}));
}

}  // namespace

Outcome ca_csharp_swift(Job& job) { return cs_run(job, job.units); }

Outcome ca_java_swift(Job& job) { return cs_run(job, job.units); }

Outcome ca_c_swift(Job& job) {
    rules::c_csharp::Result r = rules::c_csharp::lower(job.arena, job.units);
    if (!r.declined.empty()) return {Verdict::Refused, "declined: " + text::join(r.declined, "; ")};
    return cs_run(job, r.units);
}

}  // namespace cb::translate::conform
