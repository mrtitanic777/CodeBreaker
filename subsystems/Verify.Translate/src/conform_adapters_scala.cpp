// cb-unity: alone
// translate/conform_adapters_kotlin.cpp -- the adapters of the programs written as Scala (backends/scala_l2): Java as it is, C# through the rule set csharp (rules/csharp_java).
// One program of the suite, written, built with scalac where the computer has it (CB_SCALAC or the PATH) and run on the JVM; without scalac it is skipped, and the proof is
// the golden text (translate.scala_l2).
#include "core/env.hpp"
#include "core/fs.hpp"
#include "core/process.hpp"
#include "core/text.hpp"
#include "core/tools.hpp"
#include "java/production.hpp"
#include "translate/backends/scala_l2.hpp"
#include "conform/conform_internal.hpp"
#include "translate/program_judge.hpp"

namespace cb::translate::conform {

namespace stdfs = std::filesystem;
namespace dj = cb::translate::program_judge;

namespace {

// the class path of the Scala libraries: every jar in the distribution's lib folder (scala-library, scala3-library ...)
std::string scala_library() {
    const auto scalac = cb::tools::find(cb::tools::Program::scalac);
    std::string path;
    const stdfs::path lib = scalac->parent_path().parent_path() / "lib";
    std::error_code ec;
    for (const auto& e : stdfs::directory_iterator(lib, ec))
        if (e.path().extension() == ".jar" && e.path().filename().string() == "scala.jar") path += (path.empty() ? "" : ";") + fs::to_text(e.path());
    return path;
}

Outcome cs_run(Job& job, std::span<ir::Node* const> units) {
    std::vector<backends::scala_l2::File> files;
    try {
        files = backends::scala_l2::files(units);
    } catch (const Decline& d) {
        return declined(d);
    }
    const auto scalac = cb::tools::find(cb::tools::Program::scalac);
    const auto java = java::production::find_java(config::current());
    if (!scalac || !java) return {Verdict::Skipped, "needs scalac (CB_SCALAC or the PATH) and a JDK"};
    const stdfs::path folder = job.work / "scala";
    fs::make_dirs(folder);
    process::ProcessSpec build;
    build.argv = {fs::to_text(*scalac), "-color:never", "-nowarn", "-d", fs::to_text(folder / "classes")};
    fs::make_dirs(folder / "classes");
    std::string main;
    for (const backends::scala_l2::File& f : files) {
        fs::write_text(folder / "src" / fs::from_text(f.path), f.text);
        if (const auto keep = env::get("CB_KEEP_SRC")) fs::write_text(fs::from_text(*keep) / "scala" / job.program.id / fs::from_text(f.path), f.text);
        build.argv.push_back(fs::to_text(folder / "src" / fs::from_text(f.path)));
    }
    build.err = process::Capture::Merge;
    build.timeout = std::chrono::seconds(600);
    const process::ProcessResult built = process::run(build);
    if (built.exit_code != 0) return no_compile(built);
    // the object whose main runs: the program's own (the first with a main method)
    for (ir::Node* node : units) {
        const auto* unit = ir::get<ir::Unit>(node);
        for (ir::Node* type : unit->types)
            if (const auto* c = ir::get<ir::ClassDecl>(type))
                for (ir::Node* m : c->members)
                    if (const auto* d = ir::get<ir::MethodDecl>(m); d != nullptr && d->name == "main" && d->sym && d->sym->is_static && main.empty())
                        main = (unit->package && !unit->package->empty() ? *unit->package + "." : std::string()) + c->name.value_or("");
    }
    if (main.empty()) return {Verdict::Refused, "no main to run"};
    process::ProcessSpec run;
    run.argv = {fs::to_text(*java), "-cp", fs::to_text(folder / "classes") + fs::kPathListSeparator + scala_library(), main};
    run.timeout = std::chrono::seconds(60);
    const dj::Run out = run_of(process::run(run));
    return job.compare(out);
}

}  // namespace

Outcome ca_java_scala(Job& job) { return cs_run(job, job.units); }

Outcome ca_csharp_scala(Job& job) { return via_java(job, cs_run); }

}  // namespace cb::translate::conform
