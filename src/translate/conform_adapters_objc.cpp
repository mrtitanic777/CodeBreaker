// translate/conform_adapters_objc.cpp -- the adapters of the programs written as Objective-C (backends/objc_l2): C# and Java as they are, C through the rule set c.
// One program of the suite, written and type-checked with clang against a stand-in for the Foundation header (clang has the Objective-C front end; no Objective-C runtime
// is on this computer to link and run it). Where CB_OBJC_FLAGS names a GNUstep runtime (compiler flags, e.g. -fobjc-runtime=gnustep-2.0 -I... -L... -lobjc) the program is built and run.
#include <format>
#include <optional>

#include "core/fs.hpp"
#include "core/process.hpp"
#include "core/text.hpp"
#include "translate/backends/objc_l2.hpp"
#include "translate/conform_internal.hpp"
#include "translate/dotnet/judge.hpp"
#include "translate/rules/c_csharp.hpp"

namespace cb::translate::conform {

namespace stdfs = std::filesystem;
namespace dj = cb::translate::dotnet::judge;

namespace {

Outcome co_run(Job& job, std::span<ir::Node* const> units) {
    std::vector<backends::objc_l2::File> files;
    try {
        files = backends::objc_l2::files(units);
    } catch (const backends::objc_l2::Decline& d) {
        return {Verdict::Refused, std::string("declined: ") + d.what()};
    }
    const auto clang = backends::objc_l2::find_clang();
    if (!clang) return {Verdict::Skipped, "needs clang, which is not on this computer"};
    const stdfs::path folder = job.work / "objc";
    fs::make_dirs(folder / "Foundation");
    for (const backends::objc_l2::File& f : files) fs::write_text(folder / fs::from_text(f.path), f.text);
    const auto flags = fs::get_env("CB_OBJC_FLAGS");
    process::ProcessSpec spec;
    spec.argv = {fs::to_text(*clang), "-x", "objective-c", "-fwrapv", "-w"};
    if (flags) {
        for (const std::string_view f : text::split(*flags, ' '))
            if (!f.empty()) spec.argv.emplace_back(f);
        spec.argv.insert(spec.argv.end(), {fs::to_text(folder / "Program.m"), "-o", fs::to_text(folder / "Program.exe")});
    } else {
        fs::write_text(folder / "Foundation" / "Foundation.h", backends::objc_l2::stub_foundation_header());
        spec.argv.insert(spec.argv.end(), {"-fobjc-runtime=gnustep-2.0", "-fsyntax-only", "-I" + fs::to_text(folder), fs::to_text(folder / "Program.m")});
    }
    spec.err = process::Capture::Merge;
    spec.timeout = std::chrono::seconds(120);
    const process::ProcessResult built = process::run(spec);
    if (built.exit_code != 0) return {Verdict::NoCompile, dj::first_errors(std::string(as_text(built.out)))};
    if (!flags) return {Verdict::Skipped, "type-checks with clang (-fsyntax-only, against a stand-in for Foundation); needs an Objective-C runtime (GNUstep: CB_OBJC_FLAGS) to run"};
    return job.compare(run_executable(folder / "Program.exe", {}));
}

}  // namespace

Outcome ca_csharp_objc(Job& job) { return co_run(job, job.units); }

Outcome ca_java_objc(Job& job) { return co_run(job, job.units); }

Outcome ca_c_objc(Job& job) {
    rules::c_csharp::Result r = rules::c_csharp::lower(job.arena, job.units);
    if (!r.declined.empty()) return {Verdict::Refused, "declined: " + text::join(r.declined, "; ")};
    return co_run(job, r.units);
}

}  // namespace cb::translate::conform
