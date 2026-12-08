// translate/conform_adapters_swift.cpp -- the adapters of the programs written as Swift (backends/swift_l2): C# and Java as they are, C through the rule set c.
// One program of the suite, written, built with swiftc and run. Not proved here: there is no Swift toolchain on this computer, so the suite reports `skipped`.
#include <format>
#include <optional>

#include "core/env.hpp"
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
    const auto env = backends::swift_l2::find_environment();
    if (!env) return {Verdict::Skipped, "needs Swift for Windows (toolchains/swift, or CB_SWIFTC), which is not on this computer"};
    const stdfs::path folder = job.work / "swift";
    fs::make_dirs(folder);
    for (const backends::swift_l2::File& f : files) fs::write_text(folder / fs::from_text(f.path), f.text);
    // swiftc links with the MSVC linker: it is run where Visual Studio's environment is set. The standard library is linked in
    // (-static-stdlib): the program then needs none of the Swift runtime's DLLs, which a toolchain unpacked without its runtime
    // package lacks (swiftSwiftOnoneSupport.dll: every program stopped at load with 0xC0000135)
    fs::write_text(folder / "build.cmd", "@echo off\r\ncall \"" + fs::to_text(env->vcvars) + "\" >nul 2>&1\r\n\"" + fs::to_text(env->swiftc) + "\" -sdk \"" + fs::to_text(env->sdk) + "\" -Onone -static-stdlib main.swift -o Program.exe\r\n");
    process::ProcessSpec spec;
    spec.argv = {"cmd.exe", "/c", fs::to_text(folder / "build.cmd")};
    spec.cwd = folder;
    spec.env["PATH"] = env->path + ";" + env::get("PATH").value_or("");
    spec.err = process::Capture::Merge;
    spec.timeout = std::chrono::seconds(600);
    const process::ProcessResult built = process::run(spec);
    if (!stdfs::exists(folder / "Program.exe")) return {Verdict::NoCompile, dj::first_errors(std::string(as_text(built.out)))};
    process::ProcessSpec go;
    go.argv = {fs::to_text(folder / "Program.exe")};
    go.env["PATH"] = env->path + ";" + env::get("PATH").value_or("");
    go.timeout = std::chrono::seconds(60);
    const process::ProcessResult ran = process::run(go);
    dj::Run result;
    result.ok = true;
    result.exit = ran.timed_out ? std::nullopt : std::optional<std::uint32_t>(ran.exit_code);
    result.out = std::string(as_text(ran.out));
    result.err = std::string(as_text(ran.err));
    return job.compare(result);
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
