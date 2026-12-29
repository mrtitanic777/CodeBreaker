// part.cpp -- what Java brings to CodeBreaker: its commands and the files it understands (base/part.hpp).
// cb-unity: alone (a program without parts must not link in what this one needs)
#include <format>
#include <stdexcept>

#include "base/config.hpp"
#include "base/part.hpp"
#include "core/fs.hpp"
#include "core/text.hpp"
#include "java/judge_c_java_command.hpp"
#include "java/port.hpp"
#include "java/projects/contribution.hpp"
#include "java/tools.hpp"

namespace cb::parts {

namespace stdfs = std::filesystem;
using convert::NotConvertible;
using convert::Compiled;
using convert::Plan;
using convert::Reporter;
using convert::Route;
using convert::State;

namespace {

constexpr CommandDoc kDocs[] = {
    {"judge-c-java", "judge-c-java roundtrip [--keep] [--work DIR] [--main CLASS] [FILE.java ...]", "Java -> C++ -> Java on the JVM: the Java lane's C++ read back by clang, mapped back onto Java's library, written as Java, original against round-tripped"},
    {"java", "java <tool> ...", "the Java transpiler: a Java program as C++03 (convert, decompile, worklist, ...; `java --help` lists them)"},
};

void introduce(Commands& commands, const Surroundings& around) {
    commands.set("java", java::tools::runner(java::tools::Environment{around.config}));
    commands.set(translate::judge_c_java::command(translate::judge_c_java::Environment{around.config}));
}

// A folder with a Java game's source (java/port.hpp finds it: a project's workspace from any folder inside it, a decompiled game folder, a source
// tree) is converted whole: `java port` for PC, without the build, into the work folder. A folder with no Java source has no plan here.
std::optional<Plan> claim(const convert::File& file) {
    const stdfs::path& input = file.path;
    std::error_code ec;
    if (!stdfs::is_directory(input, ec)) return std::nullopt;
    const java::port::Plan p = java::port::plan(input, java::port::Platform::Pc, std::nullopt, java::projects::builtin_port_recogniser());
    if (!p.problem.empty() || !p.java_src) return std::nullopt;   // (no source in it: a game folder that would need the network to decompile)
    Plan plan;
    switch (p.kind) {
        case java::port::SourceKind::ProjectWorkspace: plan.what = p.what.empty() ? std::string("project workspace") : p.what; break;
        case java::port::SourceKind::GameFolder: plan.what = "decompiled game folder (Java source)"; break;
        default: plan.what = "folder of Java source code"; break;
    }
    const std::string t = text::lower(file.target);
    if (!(t.empty() || t == "original" || t == "cpp03" || t == "c++03" || t == "c++")) {
        plan.refusal = "A Java game's folder is converted to C++03 (choose Original or C++03); other languages are not available for a whole game yet.";
        return plan;
    }
    plan.output_name = p.name;
    Route route;
    route.name = "java-port";
    route.stages = {State::Opening, State::Translating};
    route.weights = {{State::Opening, 2}, {State::Translating, 20}, {State::Building, 70}};
    route.run = [p](Reporter& r, const stdfs::path& input, const stdfs::path& work) {
        r.enter(State::Opening);
        r.count(1, 1, p.entry_class.empty() ? fs::to_text(p.java_src->filename()) : "entry " + p.entry_class);
        r.enter(State::Translating);
        r.count(0, 1, std::format("{} Java files", p.java_files));
        // the port writes <work>/<name>/... (the C++, its CMakeLists.txt, Content); the build is left to the person
        const std::vector<std::string> args = {"port", fs::to_text(input), "--platform", "pc", "--out", fs::to_text(work), "--no-build"};
        const int code = java::tools::main(args, java::tools::Environment{config::current()});
        r.check();
        if (code != 0) throw std::runtime_error(std::format("The Java to C++ conversion stopped (exit {}); run `codebreaker java port` on the folder for the details.", code));
        r.count(1, 1, std::format("{} Java files", p.java_files));
        r.note(p.kind == java::port::SourceKind::ProjectWorkspace
                   ? std::format("{} from {}, against {} libraries.", p.converted, fs::to_text(*p.java_src), p.libraries.size())
                   : std::string());
    };
    // Building: the C++ is compiled where it now lies (<out>/<name>, with CMake: java::tools::build_pc_project), so its build folder stays usable
    route.build = [p](Reporter& r, const stdfs::path& out) {
        const stdfs::path project = out / p.name;
        r.count(0, 1, "CMake: " + p.name);
        // the build's own "[ 42%] Building CXX object ..." lines are the stage's count (no count would leave the bar where Building began)
        const java::tools::PcBuild b = java::tools::build_pc_project(project, true, [&r](std::string_view line) {
            if (const int pct = java::tools::build_percent_of_line(line); pct >= 0) {
                const std::size_t close = line.find(']');
                r.count(static_cast<std::uint64_t>(pct), 100, text::trim(line.substr(close + 1)));
            }
        });
        r.check();
        const std::string converted = p.kind == java::port::SourceKind::ProjectWorkspace ? p.converted + ". " : std::format("Converted {} Java files. ", p.java_files);
        switch (b.status) {
            case java::tools::PcBuild::Status::NoCMake:
                r.compiled({Compiled::State::NotTried, {}, "CMake is not installed."});
                throw std::runtime_error("CMake is not installed, so the converted C++ was not built (its CMakeLists.txt is written).");
            case java::tools::PcBuild::Status::Failed:
                throw std::runtime_error(std::format("The converted C++ did not build (exit {}; the log is {}):\n{}", b.exit_code, fs::to_text(b.log), b.tail));
            case java::tools::PcBuild::Status::Built:
                r.count(1, 1, b.exe.empty() ? std::string("built") : fs::to_text(b.exe.filename()));
                r.compiled({Compiled::State::Built, b.exe.empty() ? stdfs::path(p.name) : b.exe.lexically_relative(out),
                            "The game is ready to try: it was built, but not run."});
                r.note(converted + "Built " + (b.exe.empty() ? fs::to_text(project) : fs::to_text(b.exe)) + ".");
                break;
        }
    };
    plan.route = std::move(route);
    return plan;
}

}  // namespace

extern const Part Java;
const Part Java{"Java", kDocs, introduce, claim};

}  // namespace cb::parts
