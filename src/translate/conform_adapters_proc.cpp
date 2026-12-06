// translate/conform_adapters_proc.cpp -- the adapters of the programs written as D (backends/d_l2), Fortran, Ada and Zig (backends/proc_l2): Java and C# as they are, C through the
// rule set c. One program of the suite, written, built with the language's compiler (ldc2 under Visual Studio's linker; gfortran and gnatmake from toolchains/msys2; zig) and run.
#include <format>
#include <functional>
#include <optional>

#include "core/env.hpp"
#include "core/fs.hpp"
#include "core/process.hpp"
#include "core/text.hpp"
#include "translate/backends/d_l2.hpp"
#include "translate/backends/proc_l2.hpp"
#include "translate/backends/toolfind.hpp"
#include "translate/conform_internal.hpp"
#include "translate/dotnet/judge.hpp"
#include "translate/rules/c_csharp.hpp"

namespace cb::translate::conform {

namespace stdfs = std::filesystem;
namespace dj = cb::translate::dotnet::judge;
namespace proc = cb::translate::backends::proc_l2;

namespace {

struct Built {
    bool ok = false;
    std::string log;
};

Built build(const stdfs::path& folder, const std::vector<std::string>& argv, const std::string& path_prepend) {
    process::ProcessSpec spec;
    spec.argv = argv;
    spec.cwd = folder;
    if (!path_prepend.empty()) spec.env["PATH"] = path_prepend + ";" + env::get("PATH").value_or("");
    spec.err = process::Capture::Merge;
    spec.timeout = std::chrono::seconds(600);
    const process::ProcessResult r = process::run(spec);
    return {stdfs::exists(folder / "Program.exe"), std::string(as_text(r.out))};
}

Outcome run_and_compare(Job& job, const stdfs::path& folder, const std::string& path_prepend, bool text_on_stderr) {
    process::ProcessSpec go;
    go.argv = {fs::to_text(folder / "Program.exe")};
    if (!path_prepend.empty()) go.env["PATH"] = path_prepend + ";" + env::get("PATH").value_or("");
    go.timeout = std::chrono::seconds(60);
    const process::ProcessResult ran = process::run(go);
    dj::Run result;
    result.ok = true;
    result.exit = ran.timed_out ? std::nullopt : std::optional<std::uint32_t>(ran.exit_code);
    // (Zig's std.debug.print writes to the error stream: that is the program's text there)
    result.out = std::string(as_text(text_on_stderr ? ran.err : ran.out));
    result.err = text_on_stderr ? std::string() : std::string(as_text(ran.err));
    return job.compare(result);
}

Outcome proc_run(Job& job, std::span<ir::Node* const> units, proc::Dialect d) {
    std::vector<proc::File> files;
    try {
        files = proc::files(units, d);
    } catch (const proc::Decline& e) {
        return {Verdict::Refused, std::string("declined: ") + e.what()};
    }
    const char* name = d == proc::Dialect::Fortran ? "fortran" : d == proc::Dialect::Ada ? "ada" : "zig";
    const auto tool = d == proc::Dialect::Fortran ? proc::find_gfortran() : d == proc::Dialect::Ada ? proc::find_gnatmake() : proc::find_zig();
    if (!tool) return {Verdict::Skipped, std::string("needs the ") + name + " compiler (toolchains/msys2 for Fortran and Ada, toolchains/zig), which is not on this computer"};
    const stdfs::path folder = job.work / name;
    fs::make_dirs(folder);
    for (const proc::File& f : files) fs::write_text(folder / fs::from_text(f.path), f.text);
    const std::string bin = fs::to_text(tool->parent_path());
    Built b;
    if (d == proc::Dialect::Fortran) {
        b = build(folder, {fs::to_text(*tool), "-fwrapv", "-fno-range-check", "-ffree-line-length-none", "-O0", "-w", "app.f90", "-o", "Program.exe"}, bin);
    } else if (d == proc::Dialect::Ada) {
        b = build(folder, {fs::to_text(*tool), "-gnatp", "-O0", "-fwrapv", "-q", "app.adb", "-o", "Program.exe"}, bin);
    } else {
        const std::string cache = fs::to_text(job.work.parent_path() / "zig-cache");
        b = build(folder, {fs::to_text(*tool), "build-exe", "app.zig", "-femit-bin=Program.exe", "--cache-dir", cache, "--global-cache-dir", cache}, "");
    }
    if (!b.ok) return {Verdict::NoCompile, dj::first_errors(b.log)};
    return run_and_compare(job, folder, d == proc::Dialect::Zig ? std::string() : bin, d == proc::Dialect::Zig);
}

Outcome d_run(Job& job, std::span<ir::Node* const> units) {
    namespace d = backends::d_l2;
    std::vector<d::File> files;
    try {
        files = d::files(units);
    } catch (const d::Decline& e) {
        return {Verdict::Refused, std::string("declined: ") + e.what()};
    }
    const auto ldc = d::find_ldc();
    if (!ldc) return {Verdict::Skipped, "needs LDC (toolchains/ldc, or CB_LDC2), which is not on this computer"};
    const auto vcvars = backends::toolfind::vcvars();
    if (!vcvars) return {Verdict::Skipped, "needs Visual Studio's vcvars64.bat (CB_VCVARS), which is not on this computer"};
    const stdfs::path folder = job.work / "d";
    fs::make_dirs(folder);
    for (const d::File& f : files) fs::write_text(folder / fs::from_text(f.path), f.text);
    // ldc2 links with the MSVC linker: it is run where Visual Studio's environment is set
    fs::write_text(folder / "build.cmd", "@echo off\r\ncall \"" + fs::to_text(*vcvars) + "\" >nul 2>&1\r\n\"" + fs::to_text(*ldc) + "\" -O0 -of=Program.exe app.d\r\n");
    const Built b = build(folder, {"cmd.exe", "/c", fs::to_text(folder / "build.cmd")}, "");
    if (!b.ok) return {Verdict::NoCompile, dj::first_errors(b.log)};
    return run_and_compare(job, folder, fs::to_text(ldc->parent_path()), false);
}

Outcome via_c(Job& job, const std::function<Outcome(std::span<ir::Node* const>)>& run) {
    rules::c_csharp::Result r = rules::c_csharp::lower(job.arena, job.units);
    if (!r.declined.empty()) return {Verdict::Refused, "declined: " + text::join(r.declined, "; ")};
    return run(r.units);
}

}  // namespace

Outcome ca_java_d(Job& job) { return d_run(job, job.units); }
Outcome ca_csharp_d(Job& job) { return d_run(job, job.units); }
Outcome ca_c_d(Job& job) { return via_c(job, [&](std::span<ir::Node* const> u) { return d_run(job, u); }); }

Outcome ca_java_fortran(Job& job) { return proc_run(job, job.units, proc::Dialect::Fortran); }
Outcome ca_csharp_fortran(Job& job) { return proc_run(job, job.units, proc::Dialect::Fortran); }
Outcome ca_c_fortran(Job& job) { return via_c(job, [&](std::span<ir::Node* const> u) { return proc_run(job, u, proc::Dialect::Fortran); }); }

Outcome ca_java_ada(Job& job) { return proc_run(job, job.units, proc::Dialect::Ada); }
Outcome ca_csharp_ada(Job& job) { return proc_run(job, job.units, proc::Dialect::Ada); }
Outcome ca_c_ada(Job& job) { return via_c(job, [&](std::span<ir::Node* const> u) { return proc_run(job, u, proc::Dialect::Ada); }); }

Outcome ca_java_zig(Job& job) { return proc_run(job, job.units, proc::Dialect::Zig); }
Outcome ca_csharp_zig(Job& job) { return proc_run(job, job.units, proc::Dialect::Zig); }
Outcome ca_c_zig(Job& job) { return via_c(job, [&](std::span<ir::Node* const> u) { return proc_run(job, u, proc::Dialect::Zig); }); }

}  // namespace cb::translate::conform
