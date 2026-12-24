// translate/conform_adapters_objc.cpp -- the adapters of the programs written as Objective-C (backends/objc_l2): C# and Java as they are, C through the rule set c.
// One program of the suite, written and type-checked with clang against a stand-in for the Foundation header (clang has the Objective-C front end; no Objective-C runtime
// is on this computer to link and run it). Where CB_OBJC_FLAGS names a GNUstep runtime (compiler flags, e.g. -fobjc-runtime=gnustep-2.0 -I... -L... -lobjc) the program is built and run.
#include <format>
#include <optional>

#include "core/env.hpp"
#include "core/fs.hpp"
#include "core/process.hpp"
#include "core/tools.hpp"
#include "translate/backends/objc_l2.hpp"
#include "verify/translate/conform_internal.hpp"
#include "translate/dotnet/judge.hpp"

namespace cb::translate::conform {

namespace stdfs = std::filesystem;
namespace dj = cb::translate::dotnet::judge;

namespace {

Outcome co_run(Job& job, std::span<ir::Node* const> units) {
    std::vector<backends::objc_l2::File> files;
    try {
        files = backends::objc_l2::files(units);
    } catch (const Decline& d) {
        return declined(d);
    }
    const auto clang = cb::tools::find(cb::tools::Program::mingw_clang);
    if (!clang) return {Verdict::Skipped, "needs clang, which is not on this computer"};
    const stdfs::path folder = job.work / "objc";
    fs::make_dirs(folder / "Foundation");
    for (const backends::objc_l2::File& f : files) fs::write_text(folder / fs::from_text(f.path), f.text);
    const auto runtime = backends::objc_l2::find_runtime();
    fs::write_text(folder / "Foundation" / "Foundation.h", backends::objc_l2::stub_foundation_header());
    const std::string path_with_runtime = runtime ? fs::to_text(*runtime / "bin") + ";" + env::get("PATH").value_or("") : std::string();
    process::ProcessSpec spec;
    spec.argv = {fs::to_text(*clang), "-x", "objective-c", "-fwrapv", "-w", "-fobjc-runtime=gnustep-2.0", "-I" + fs::to_text(folder)};
    if (runtime) {
        spec.argv.insert(spec.argv.end(), {"-fuse-ld=lld", "-I" + fs::to_text(*runtime / "include"), fs::to_text(folder / "Program.m"), "-o", fs::to_text(folder / "Program.exe"), "-L" + fs::to_text(*runtime / "lib"), "-lobjc", "-lstdc++"});
        spec.env["PATH"] = path_with_runtime;
    } else {
        spec.argv.insert(spec.argv.end(), {"-fsyntax-only", fs::to_text(folder / "Program.m")});
    }
    spec.err = process::Capture::Merge;
    spec.timeout = std::chrono::seconds(120);
    const process::ProcessResult built = process::run(spec);
    if (built.exit_code != 0) return no_compile(built);
    if (!runtime) return {Verdict::Skipped, "type-checks with clang (-fsyntax-only); needs the Objective-C runtime (libobjc2 under toolchains/msys2) to run"};
    process::ProcessSpec go;
    go.argv = {fs::to_text(folder / "Program.exe")};
    go.env["PATH"] = path_with_runtime;
    go.timeout = std::chrono::seconds(60);
    const dj::Run result = run_of(process::run(go));
    return job.compare(result);
}

}  // namespace

Outcome ca_csharp_objc(Job& job) { return co_run(job, job.units); }

Outcome ca_java_objc(Job& job) { return co_run(job, job.units); }

Outcome ca_c_objc(Job& job) { return via_c(job, co_run); }

}  // namespace cb::translate::conform
