// translate/conform_adapters_managed.cpp -- the adapters of the C# programs written by the Java-shaped back ends: C# as Java (backends/java_l2) and C# as C
// (backends/c_java), both after the rule set csharp (rules/csharp_java). One program of the suite, restated, written, built with the target's own toolchain and run.
#include <format>
#include <optional>

#include "core/fs.hpp"
#include "core/text.hpp"
#include "java/production.hpp"
#include "java/backends/c_java.hpp"
#include "translate/backends/java_l2.hpp"
#include "conform/conform_internal.hpp"
#include "translate/java_judge.hpp"
#include "translate/program_judge.hpp"
#include "translate/rules/csharp_java.hpp"

namespace cb::translate::conform {

namespace stdfs = std::filesystem;
namespace dj = cb::translate::program_judge;
namespace java_judge = cb::translate::java_judge;

namespace {

// The qualified and the simple name of the class whose static main(String[]) starts the restated program.
std::pair<std::string, std::string> cm_main_class(std::span<ir::Node* const> units) {
    for (ir::Node* node : units) {
        const auto* unit = ir::get<ir::Unit>(node);
        if (unit == nullptr) continue;
        for (ir::Node* type : unit->types) {
            const auto* cls = ir::get<ir::ClassDecl>(type);
            if (cls == nullptr || !cls->name) continue;
            for (ir::Node* member : cls->members) {
                const auto* m = ir::get<ir::MethodDecl>(member);
                if (m != nullptr && m->name == "main" && m->sym && m->sym->is_static && m->params.size() == 1)
                    return {unit->package && !unit->package->empty() ? *unit->package + "." + *cls->name : *cls->name, *cls->name};
            }
        }
    }
    return {};
}

// The program restated, or the Refused outcome that says what C# has in it that Java cannot carry.
std::optional<Outcome> cm_restate(Job& job, std::vector<ir::Node*>& restated) {
    rules::csharp_java::Result r = rules::csharp_java::lower(job.arena, job.units);
    if (!r.declined.empty()) return Outcome{Verdict::Refused, "declined: " + text::join(r.declined, "; ")};
    restated = std::move(r.units);
    if (cm_main_class(restated).first.empty()) return Outcome{Verdict::Refused, "no Main to run"};
    return std::nullopt;
}

}  // namespace

Outcome ca_csharp_as_java(Job& job) {
    std::vector<ir::Node*> restated;
    if (const auto refused = cm_restate(job, restated)) return *refused;
    std::vector<backends::java_l2::File> files;
    try {
        files = backends::java_l2::files(restated);
    } catch (const Decline& d) {
        return declined(d);
    }
    const auto java = java::production::find_java(config::current());
    const stdfs::path src = job.work / "java" / "src";
    fs::make_dirs(src);
    for (const backends::java_l2::File& f : files) fs::write_text(src / fs::from_text(f.path), f.text);
    const stdfs::path javac = java->parent_path() / (java->extension() == ".exe" ? "javac.exe" : "javac");
    const dj::Run run = java_judge::java(java_judge::Jdk{javac, *java}, src, cm_main_class(restated).first, job.work / "java" / "run");
    if (!run.ok) return {Verdict::NoCompile, dj::first_errors(run.log)};
    return job.compare(run);
}

Outcome ca_csharp_as_c(Job& job) {
    std::vector<ir::Node*> restated;
    if (const auto refused = cm_restate(job, restated)) return *refused;
    const backends::c_java::Built built = backends::c_java::build(job.arena, restated, job.work / "c");
    if (!built.exe) return built_or_declined(built.why);
    return job.compare(run_executable(*built.exe, cm_main_class(restated).second));
}

}  // namespace cb::translate::conform
