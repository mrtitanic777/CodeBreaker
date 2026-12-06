// cb-unity: alone
// translate/conform_adapters_fsharp.cpp -- the adapters of the programs written as F# (backends/fsharp_l2): C# as it is, C through the rule set c. One program of the
// suite, written, compiled with the SDK's own fsc.dll and run on the installed runtime.
#include "core/env.hpp"
#include "core/fs.hpp"
#include "core/text.hpp"
#include "translate/backends/fsharp_build.hpp"
#include "translate/backends/fsharp_l2.hpp"
#include "translate/conform_internal.hpp"
#include "translate/dotnet/judge.hpp"
#include "translate/rules/c_csharp.hpp"

namespace cb::translate::conform {

namespace stdfs = std::filesystem;
namespace dj = cb::translate::dotnet::judge;

namespace {

Outcome cf_run(Job& job, std::span<ir::Node* const> units) {
    std::vector<backends::fsharp_l2::File> files;
    try {
        files = backends::fsharp_l2::files(units);
    } catch (const backends::fsharp_l2::Decline& d) {
        return {Verdict::Refused, std::string("declined: ") + d.what()};
    }
    const auto sdk = dotnet::Sdk::find();
    if (!sdk || !backends::fsharp_l2::available(*sdk)) return {Verdict::Skipped, "needs the .NET SDK with its F# compiler"};
    const stdfs::path folder = job.work / "fs";
    fs::make_dirs(folder);
    fs::write_text(folder / "Program.fs", files.front().text);
    if (const auto keep = env::get("CB_FSHARP_KEEP")) fs::write_text(fs::from_text(*keep) / (job.program.id + ".fs"), files.front().text);
    if (const auto error = backends::fsharp_l2::build(*sdk, folder / "Program.fs", folder)) return {Verdict::NoCompile, *error};
    const dotnet::RunResult ran = sdk->run(folder / "Program.dll");
    dj::Run run;
    run.ok = true;
    run.exit = ran.exit_code;
    run.out = ran.out;
    run.err = ran.err;
    return job.compare(run);
}

}  // namespace

Outcome ca_csharp_fsharp(Job& job) { return cf_run(job, job.units); }

Outcome ca_c_fsharp(Job& job) {
    rules::c_csharp::Result r = rules::c_csharp::lower(job.arena, job.units);
    if (!r.declined.empty()) return {Verdict::Refused, "declined: " + text::join(r.declined, "; ")};
    return cf_run(job, r.units);
}

}  // namespace cb::translate::conform
