// translate/conform_adapters_vbnet.cpp -- the adapters of the programs written as VB.NET (backends/vbnet_l2): C# and Java as they are, C through the rule set c.
// One program of the suite, written, compiled with the SDK's own Roslyn (vbc.dll, as the C# programs are with csc.dll) and run on the installed runtime.
#include <algorithm>
#include <format>
#include <optional>

#include "core/fs.hpp"
#include "core/process.hpp"
#include "core/text.hpp"
#include "translate/backends/vbnet_l2.hpp"
#include "translate/conform_internal.hpp"
#include "translate/dotnet/judge.hpp"
#include "translate/dotnet/package.hpp"
#include "translate/rules/c_csharp.hpp"

namespace cb::translate::conform {

namespace stdfs = std::filesystem;
namespace dj = cb::translate::dotnet::judge;

namespace {

// The qualified name of the class whose static main/Main starts the program.
std::string cv_main_class(std::span<ir::Node* const> units) {
    for (ir::Node* node : units) {
        const auto* unit = ir::get<ir::Unit>(node);
        if (unit == nullptr) continue;
        for (ir::Node* type : unit->types) {
            const auto* cls = ir::get<ir::ClassDecl>(type);
            if (cls == nullptr || !cls->name) continue;
            for (ir::Node* member : cls->members) {
                const auto* m = ir::get<ir::MethodDecl>(member);
                if (m == nullptr || !m->sym || !m->sym->is_static || m->params.size() > 1) continue;
                if (m->name == "main" || m->name == "Main") return unit->package && !unit->package->empty() ? *unit->package + "." + *cls->name : *cls->name;
            }
        }
    }
    return {};
}

// The units written as VB.NET, compiled by the SDK's vbc and run. A Decline is a refusal with its reason, a compile error is NoCompile.
Outcome cv_run(Job& job, std::span<ir::Node* const> units) {
    std::vector<backends::vbnet_l2::File> files;
    try {
        files = backends::vbnet_l2::files(units);
    } catch (const backends::vbnet_l2::Decline& d) {
        return {Verdict::Refused, std::string("declined: ") + d.what()};
    }
    const auto sdk = dotnet::Sdk::find();
    if (!sdk || !sdk->available()) return {Verdict::Skipped, "needs the .NET SDK, which is not on this computer"};
    const std::string main = cv_main_class(units);
    if (main.empty()) return {Verdict::Refused, "no Main to run"};
    const stdfs::path folder = job.work / "vb";
    fs::make_dirs(folder);
    std::vector<std::string> args = {"-nologo", "-nostdlib", "-target:exe", "-out:" + fs::to_text(folder / "Program.dll"), "-vbruntime-", "-define:_MYTYPE=\\\"Empty\\\"",
                                     "-main:" + main, "-nowarn:BC42016,BC42020,BC42021,BC42022,BC42024,BC42025,BC42026,BC42104,BC42105,BC42106,BC42107,BC40008,BC40003"};
    for (const std::string& a : backends::vbnet_l2::compile_arguments()) args.push_back(a);
    std::vector<std::string> framework;
    for (const auto& e : stdfs::directory_iterator(*sdk->reference_dir()))
        if (e.path().extension() == ".dll") framework.push_back("-r:" + fs::to_text(e.path()));
    std::ranges::sort(framework);
    args.insert(args.end(), framework.begin(), framework.end());
    for (const backends::vbnet_l2::File& f : files) {
        fs::write_text(folder / fs::from_text(f.path), f.text);
        args.push_back(fs::to_text(folder / fs::from_text(f.path)));
    }
    std::vector<std::string> lines;
    for (const std::string& a : args) lines.push_back(a.find(' ') != std::string::npos || a.find('"') != std::string::npos ? "\"" + a + "\"" : a);
    fs::write_text(folder / "build.rsp", text::join(lines, "\n"));
    process::ProcessSpec spec;
    spec.argv = {fs::to_text(sdk->exe()), fs::to_text(*sdk->roslyn_dir() / "vbc.dll"), "-noconfig", "@" + fs::to_text(folder / "build.rsp")};
    spec.err = process::Capture::Merge;
    spec.timeout = std::chrono::seconds(300);
    const process::ProcessResult built = process::run(spec);
    if (built.exit_code != 0 || !stdfs::exists(folder / "Program.dll")) return {Verdict::NoCompile, dj::first_errors(std::string(as_text(built.out)))};
    sdk->write_runtimeconfig(folder / "Program.dll");
    const dotnet::RunResult ran = sdk->run(folder / "Program.dll");
    dj::Run run;
    run.ok = true;
    run.exit = ran.exit_code;
    run.out = ran.out;
    run.err = ran.err;
    return job.compare(run);
}

}  // namespace

Outcome ca_csharp_vbnet(Job& job) { return cv_run(job, job.units); }

Outcome ca_java_vbnet(Job& job) { return cv_run(job, job.units); }

Outcome ca_c_vbnet(Job& job) {
    rules::c_csharp::Result r = rules::c_csharp::lower(job.arena, job.units);
    if (!r.declined.empty()) return {Verdict::Refused, "declined: " + text::join(r.declined, "; ")};
    return cv_run(job, r.units);
}

}  // namespace cb::translate::conform
