// translate/conform_adapters_swift.cpp -- the adapters of the programs written as Swift (backends/swift_l2): C# and Java as they are, C through the rule set c.
// One program of the suite, written, built and run: with swiftc where there is one, else with CodeBreaker's own Swift compiler (build/swift_program.hpp).
#include <format>
#include <optional>

#include "build/swift_program.hpp"
#include "core/env.hpp"
#include "core/fs.hpp"
#include "core/process.hpp"
#include "translate/backends/swift_l2.hpp"
#include "conform/conform_internal.hpp"
#include "translate/program_judge.hpp"

namespace cb::translate::conform {

namespace stdfs = std::filesystem;
namespace dj = cb::translate::program_judge;

namespace {

Outcome cs_run(Job& job, std::span<ir::Node* const> units) {
    std::vector<backends::swift_l2::File> files;
    try {
        files = backends::swift_l2::files(units);
    } catch (const Decline& d) {
        return declined(d);
    }
    const auto env = backends::swift_l2::find_environment();
    const stdfs::path folder = job.work / "swift";
    fs::make_dirs(folder);
    if (!env) {
        if (!build::swift::runs_here()) return {Verdict::Skipped, "needs Swift (toolchains/swift, or CB_SWIFTC), which is not on this computer"};
        std::vector<build::swift::SourceText> sources;
        for (const backends::swift_l2::File& f : files) sources.push_back({f.text, f.path});
        const build::swift::Built built = build::swift::build(sources, folder / "Program.exe");
        return built.ok ? job.compare(run_executable(folder / "Program.exe", "")) : Outcome{Verdict::NoCompile, dj::first_errors(built.log)};
    }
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
    if (!stdfs::exists(folder / "Program.exe")) return no_compile(built);
    process::ProcessSpec go;
    go.argv = {fs::to_text(folder / "Program.exe")};
    go.env["PATH"] = env->path + ";" + env::get("PATH").value_or("");
    go.timeout = std::chrono::seconds(60);
    const dj::Run result = run_of(process::run(go));
    return job.compare(result);
}

}  // namespace

Outcome ca_csharp_swift(Job& job) { return cs_run(job, job.units); }

Outcome ca_java_swift(Job& job) { return cs_run(job, job.units); }

Outcome ca_c_swift(Job& job) { return via_c(job, cs_run); }

}  // namespace cb::translate::conform
