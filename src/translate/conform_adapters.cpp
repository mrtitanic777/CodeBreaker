// translate/conform_adapters.cpp -- how each back end is run on a frozen program: write it, build it with the target's own toolchain, run it.
//
// An adapter is the one place that knows a back end's entry point for L2 units of one source language and how its output is built. A new back
// end that registers itself (registry.hpp) shows in the matrix at once; adding its Adapter here gives it results. The rest of the suite (the
// corpus, the comparison, the cache, the report) does not change.
#include <algorithm>
#include <filesystem>
#include <format>
#include <map>
#include <mutex>

#include <nlohmann/json.hpp>

#include "core/error.hpp"
#include "core/json.hpp"
#include "core/fs.hpp"
#include "core/process.hpp"
#include "core/text.hpp"
#include "dotnet/decompiler/csharp/l2_syntax_builder.hpp"
#include "java/assembly.hpp"
#include "java/jar.hpp"
#include "java/paths.hpp"
#include "translate/backends/c_java.hpp"
#include "translate/backends/cpp17.hpp"
#include "translate/backends/csharp_cpp17.hpp"
#include "translate/backends/go_java.hpp"
#include "translate/backends/java.hpp"
#include "translate/backends/scala_l2.hpp"
#include "translate/backends/kotlin_l2.hpp"
#include "translate/backends/pascal_l2.hpp"
#include "translate/backends/vb6_l2.hpp"
#include "translate/backends/objc_l2.hpp"
#include "translate/backends/swift_l2.hpp"
#include "translate/backends/d_l2.hpp"
#include "translate/backends/proc_l2.hpp"
#include "translate/backends/go.hpp"
#include "translate/backends/rust.hpp"
#include "translate/backends/rust_java.hpp"
#include "translate/conform_internal.hpp"
#include "translate/dotnet/package.hpp"
#include "translate/judge_cs_cpp_command.hpp"
#include "translate/judge_native_jvm.hpp"
#include "translate/native_l2.hpp"
#include "translate/rules/java_csharp.hpp"

namespace cb::translate::conform {

namespace stdfs = std::filesystem;
namespace dj = cb::translate::dotnet::judge;
namespace cs = cb::dotnet::decompiler::csharp;

// ---- the machine's tools ----------------------------------------------------------------------------------------------------------------

namespace {

bool ca_file(const stdfs::path& p) {
    std::error_code ec;
    return stdfs::is_regular_file(p, ec);
}

bool ca_on_path(std::string_view exe) { return fs::which(exe).has_value(); }

std::optional<stdfs::path> ca_javac() {
    const auto java = java::jar::find_java({});
    if (!java) return std::nullopt;
    const stdfs::path javac = java->parent_path() / (java->extension() == ".exe" ? "javac.exe" : "javac");
    return ca_file(javac) ? std::optional<stdfs::path>(javac) : std::nullopt;
}

std::string ca_check(const std::string& tool) {
    if (tool == "jdk") return ca_javac() ? "" : "a JDK (java and javac)";
    if (tool == "dotnet") {
        const auto sdk = dotnet::Sdk::find();
        return sdk && sdk->available() ? "" : "the .NET SDK (dotnet.exe with Roslyn and the targeting pack)";
    }
    if (tool == "cxx") return judge_cs_cpp::find_cxx("") ? "" : "a C++17 compiler (g++, clang++ or Visual Studio's cl)";
    if (tool == "cc") return backends::c_java::vs_clang().has_value() || ca_on_path("clang.exe") || ca_on_path("gcc.exe") ? "" : "a C compiler (clang or gcc)";
    if (tool == "kotlinc") return backends::kotlin_l2::find_kotlinc() ? "" : "the Kotlin compiler (kotlinc, CB_KOTLINC)";
    if (tool == "scalac") return backends::scala_l2::find_scalac() ? "" : "the Scala compiler (scalac, CB_SCALAC)";
    if (tool == "go") return backends::go_java::find_go() ? "" : "Go (go.exe)";
    if (tool == "rustc") return backends::rust_java::find_rustc() ? "" : "Rust (rustc.exe)";
    if (tool == "fpc") return backends::pascal_l2::find_fpc() ? "" : "Free Pascal (fpc.exe)";
    if (tool == "vb6") return backends::vb6_l2::find_vb6() ? "" : "Visual Basic 6 (VB6.EXE)";
    if (tool == "clang") return backends::objc_l2::find_clang() ? "" : "clang";
    if (tool == "swiftc") return backends::swift_l2::find_swiftc() ? "" : "Swift (swiftc.exe)";
    if (tool == "ldc2") return backends::d_l2::find_ldc() ? "" : "LDC (ldc2.exe)";
    if (tool == "gfortran") return backends::proc_l2::find_gfortran() ? "" : "gfortran";
    if (tool == "gnatmake") return backends::proc_l2::find_gnatmake() ? "" : "GNAT (gnatmake)";
    if (tool == "zig") return backends::proc_l2::find_zig() ? "" : "Zig (zig.exe)";
    return "the tool " + tool;
}

}  // namespace

std::string missing_tool(const std::string& tool) {
    static std::mutex lock;
    static std::map<std::string, std::string> found;   // tool -> "" or the phrase naming it; looked for once per process
    std::lock_guard hold(lock);
    auto it = found.find(tool);
    if (it == found.end()) it = found.emplace(tool, ca_check(tool)).first;
    return it->second;
}

// ---- running what was built -------------------------------------------------------------------------------------------------------------

dj::Run run_executable(const stdfs::path& exe, const std::string& main_class, std::chrono::seconds timeout) {
    process::ProcessSpec spec;
    spec.argv = {fs::to_text(exe)};
    if (!main_class.empty()) spec.env["JRT_MAIN"] = main_class;   // (the runtimes of the Java-source back ends take the class whose main runs from here)
    spec.timeout = std::chrono::duration_cast<std::chrono::milliseconds>(timeout);
    const process::ProcessResult r = process::run(spec);
    dj::Run run;
    run.ok = true;
    run.exit = r.timed_out ? std::nullopt : std::optional<std::uint32_t>(r.exit_code);
    run.out = std::string(as_text(r.out));
    run.err = std::string(as_text(r.err));
    return run;
}

Outcome built_or_declined(const std::string& why) {
    const std::string clipped = why.size() > 1500 ? why.substr(0, 1500) : why;
    return {why.starts_with("Decline:") ? Verdict::Refused : Verdict::NoCompile, clipped};
}

namespace {

std::string ca_join(const std::vector<std::string>& parts) { return text::join(parts, "; "); }

// What the C# back end declined, as the reasons it gave.
std::vector<std::string> ca_ledger(cs::L2CSharpProgram& program) {
    std::vector<std::string> why;
    for (const cs::L2Gap& g : program.ledger()) why.push_back(std::format("{} {}: {}", g.where, g.kind, g.why));
    return why;
}

// ---- Java as C, Rust, Go, C++17: the back ends of the Java runtime family ---------------------------------------------------------------------

Outcome ca_java_c(Job& job) {
    const backends::c_java::Built built = backends::c_java::build(job.arena, job.units, job.work / "c");
    if (!built.exe) return built_or_declined(built.why);
    return job.compare(run_executable(*built.exe, job.program.main));
}

Outcome ca_java_rust(Job& job) {
    backends::rust::BuildOptions options;   // (backends/rust.hpp and go.hpp pick the rule set by the units' language)
    options.main = job.program.main;
    const backends::rust::Built built = backends::rust::build(job.arena, job.units, job.work / "rust", options);
    if (!built.exe) return built_or_declined(built.why);
    return job.compare(run_executable(*built.exe, job.program.main));
}

Outcome ca_java_go(Job& job) {
    backends::go::BuildOptions options;
    options.main = job.program.main;
    const backends::go::Built built = backends::go::build(job.arena, job.units, job.work / "go", options);
    if (!built.exe) return built_or_declined(built.why);
    return job.compare(run_executable(*built.exe, job.program.main));
}

Outcome ca_java_cpp17(Job& job) {
    const auto cxx = judge_cs_cpp::find_cxx("");
    std::vector<backends::cpp17::File> files;
    try {
        const native_l2::Library library = native_l2::Library::builtin();
        files = backends::cpp17::program_files(library, job.arena, job.units);
    } catch (const backends::cpp17::Decline& declined) {
        return {Verdict::Refused, std::string("Decline: ") + declined.what()};
    }
    const stdfs::path folder = job.work / "cpp";
    const std::vector<stdfs::path> sources = backends::cpp17::write_files(files, folder);
    const stdfs::path exe = folder / (job.program.name + ".exe");
    std::string log;
    if (!judge_cs_cpp::build_sources(*cxx, backends::cpp17::runtime_dir(), folder, sources, exe, log, 2)) return {Verdict::NoCompile, dj::first_errors(log)};
    return job.compare(run_executable(exe, job.program.main));
}

// ---- C# as C# and C++17 --------------------------------------------------------------------------------------------------------------

// The files the C# back end wrote, built and run with the installed .NET.
Outcome ca_csharp_run(Job& job, cs::L2CSharpProgram& program, const std::optional<std::string>& main) {
    const std::vector<stdfs::path> files = program.write(job.work / "cs");
    if (const std::vector<std::string> why = ca_ledger(program); !why.empty()) return {Verdict::Refused, "declined: " + ca_join(why)};
    const auto sdk = dotnet::Sdk::find();
    dj::CSharpOptions options;
    options.main = main;
    return job.compare(dj::csharp(dj::CSharpToolchain::of(*sdk), files, job.work / "run", options));
}

Outcome ca_csharp_csharp(Job& job) {
    cs::L2CSharpProgram program(job.units);
    return ca_csharp_run(job, program, std::nullopt);
}

Outcome ca_java_csharp(Job& job) {
    cs::L2CSharpOptions options;   // Java's library through the rule set java (translate/rules/java_csharp)
    options.restate_java = rules::java_csharp::csharp_restater(job.shared.java_registry());
    options.runtime_dir = job.config_root() / "translate" / "dotnet" / "runtime";
    cs::L2CSharpProgram program(job.units, options);
    return ca_csharp_run(job, program, job.program.main);
}

Outcome ca_csharp_cpp17(Job& job) {
    const auto cxx = judge_cs_cpp::find_cxx("");
    const backends::csharp_cpp17::Output out = backends::csharp_cpp17::write(job.units);
    if (!out.declined.empty()) {
        std::vector<std::string> why;
        for (const auto& g : out.declined) why.push_back(g.text());
        return {Verdict::Refused, "declined: " + ca_join(why)};
    }
    const stdfs::path folder = job.work / "cpp";
    fs::make_dirs(folder);
    const stdfs::path source = folder / (job.program.name + ".cpp");
    const stdfs::path exe = folder / (job.program.name + ".exe");
    fs::write_text(source, out.source);
    std::string log;
    if (!judge_cs_cpp::build_program(*cxx, job.config_root() / "translate" / "runtime" / "cpp17", source, exe, log)) return {Verdict::NoCompile, dj::first_errors(log)};
    return job.compare(run_executable(exe, {}));
}

// ---- Python as C++17 ---------------------------------------------------------------------------------------------------------------------

Outcome ca_python_cpp17(Job& job) {
    const auto cxx = judge_cs_cpp::find_cxx("");
    if (job.units.size() != 1 || !ir::is<ir::Unit>(job.units[0])) return {Verdict::Refused, "a Python program is one module"};
    const ir::Unit& unit = *ir::get<ir::Unit>(job.units[0]);
    const std::string name = unit.package.value_or(job.program.name);
    backends::cpp17::UnitText text;
    try {
        text = backends::cpp17::write_unit(native_l2::Library::builtin(), *job.units[0]);
    } catch (const Error& e) {
        return {Verdict::Refused, std::string("declined: ") + e.what()};
    }
    const stdfs::path folder = job.work / "cpp";
    fs::make_dirs(folder);
    fs::write_text(folder / (name + ".hpp"), text.header);
    // a main that prints each answer as one JSON line (an exception as {"error": class}), as judge-py-cpp's does
    std::string main_text = text.source + "\n#include \"py_json.hpp\"\n#include <cstdio>\nusing namespace " + name + ";\nint main() {\n";
    for (const std::string& r : python_runs(*job.units[0]))
        main_text += "    std::printf(\"%s\\n\", py::json::attempt([&](std::string& v) { py::json::put(v, " + r + "()); }).c_str());\n";
    main_text += "    return 0;\n}\n";
    const stdfs::path source = folder / (name + ".cpp");
    const stdfs::path exe = folder / (name + ".exe");
    fs::write_text(source, main_text);
    std::string log;
    if (!judge_cs_cpp::build_program(*cxx, job.config_root() / "translate" / "runtime" / "cpp17", source, exe, log)) return {Verdict::NoCompile, dj::first_errors(log)};
    const dj::Run run = run_executable(exe, {});
    if (!run.exit || *run.exit != 0) return {Verdict::Wrong, run.exit ? "exit code " + std::to_string(*run.exit) : std::string("timed out")};
    // the answers are compared as JSON (the same number may be written 1.0 or 1)
    const auto lines = [](const std::string& out) {
        std::vector<std::string> v;
        for (const std::string_view l : text::lines(out))
            if (!text::trim(l).empty()) v.emplace_back(text::trim(l));
        return v;
    };
    const std::vector<std::string> want = lines(job.expected), got = lines(run.out);
    if (want.size() != got.size()) return {Verdict::Wrong, std::format("{} answers expected, the C++ gave {}", want.size(), got.size())};
    const std::vector<std::string> runs = python_runs(*job.units[0]);
    for (std::size_t i = 0; i < want.size(); ++i) {
        Json a, b;
        if (!json::try_parse(want[i], a) || !json::try_parse(got[i], b) || a != b)
            return {Verdict::Wrong, std::format("{}: CPython gave {}, the C++ gave {}", i < runs.size() ? runs[i] : std::string("?"), want[i].substr(0, 120), got[i].substr(0, 120))};
    }
    return {Verdict::Agrees, {}};
}

// ---- Java as C++03: the console lane's back end, its bodies from the frozen L2 ---------------------------------------------------------------

// The Java lane's converter (the Xbox 360 path) with the program's frozen L2 as its front end: the class model comes from the source beside the
// L2, the bodies from the L2. The result is built for the host with the runtime's stdout switched on (CBJ_HOST_STDOUT: the console build's
// System.out is a stub that writes nothing; the switch changes nothing for it).
Outcome ca_java_cpp03(Job& job) {
    const auto cxx = judge_cs_cpp::find_cxx("");
    if (cxx->kind == judge_cs_cpp::Compiler::Msvc) return {Verdict::Skipped, "needs g++ or clang++ (the runtime's headers are found with -iquote)"};
    const java::JavaData data(job.config_root() / "java");
    java::assembly::Assembly assembly(data, [&job](Arena&, const stdfs::path&) { return job.units; });
    const stdfs::path in = job.work / "in", out = job.work / "out";
    fs::make_dirs(in);
    fs::write_file(in / job.program.source.filename(), fs::read_file(job.program.source));
    java::transpile::Summary done;
    try {
        done = assembly.converter("C++03")(in, out);
    } catch (const Error& e) {
        return {Verdict::Refused, std::string("declined: ") + e.what()};
    }
    if (!done.declined.empty()) {
        std::vector<std::string> why;
        for (const auto& [reason, count] : done.declined) why.push_back(std::format("{} x{}", reason, count));
        return {Verdict::Refused, "declined: " + ca_join(why)};
    }
    {   // a part the writer itself could not write (a CBJ-GAP: the body throws) is a refusal too, with the ledger's reason
        std::vector<std::string> why;
        for (const java::ledger::Event& e : done.ledger.events())
            if (e.rule == "untranslated") why.push_back(e.message);
        if (!why.empty()) return {Verdict::Refused, "declined: " + ca_join(why)};
    }
    {   // the console runtime's System.out writes nothing: the copy this program is built with prints (runtime/cpp03/host_stdout.inc)
        const stdfs::path header = out / "JavaRT.h";
        std::string text = fs::read_text(header);
        const std::size_t from = text.find("struct _PrintStream {");
        const std::string last = "static _PrintStream err;";
        const std::size_t to = text.find(last, from);
        if (from == std::string::npos || to == std::string::npos) return {Verdict::Refused, "the runtime's JavaRT.h has no System.out stub to switch on"};
        std::size_t begin = text.rfind('\n', from);
        begin = begin == std::string::npos ? from : begin + 1;
        text.replace(begin, to + last.size() - begin, text::replace_all(fs::read_text(job.config_root() / "translate" / "runtime" / "cpp03" / "host_stdout.inc"), "\r\n", "\n"));
        fs::write_text(header, text);
    }
    // the classes' static initialisers run first, as the converter's own start-up does (cbj_init.cpp: cbj_initAll, in dependency
    // order): without it a static whose initialiser is no constant read as zero (`static int b = a * 2;` printed 0)
    const bool init_all = ca_file(out / "cbj_init.h");
    fs::write_text(out / "conform_driver.cpp", "#include \"stdafx.h\"\n#include \"JavaRT.h\"\n" + std::string(init_all ? "#include \"cbj_init.h\"\n" : "") +
                                                   "#include \"" + job.program.main + ".h\"\nint main() {\n" + (init_all ? "    cbj_initAll();\n" : "") + "    " +
                                                   job.program.main + "::main(JArray<JavaString>(0));\n    return 0;\n}\n");
    std::vector<std::string> argv = {fs::to_text(cxx->exe), "-std=c++03", "-w", "-O0", "-iquote", fs::to_text(out), "-o", fs::to_text(out / "program.exe")};
    for (const stdfs::directory_entry& e : stdfs::directory_iterator(out))
        if (e.path().extension() == ".cpp") argv.push_back(fs::to_text(e.path()));
    process::ProcessSpec build;
    build.argv = std::move(argv);
    build.err = process::Capture::Merge;
    build.timeout = std::chrono::minutes(10);
    const process::ProcessResult built = process::run(build);
    if (built.exit_code != 0 || !ca_file(out / "program.exe")) return {Verdict::NoCompile, dj::first_errors(std::string(as_text(built.out)))};
    return job.compare(run_executable(out / "program.exe", {}));
}

// ---- C as Java -------------------------------------------------------------------------------------------------------------------------

Outcome ca_c_java(Job& job) {
    namespace jnj = judge_native_jvm;
    const judge_c_java::ProductionHost& made = job.shared.c_java_host();
    const jnj::Host& host = made.host;
    const std::string name = jnj::class_name(job.program.name);
    backends::java::Program program;
    try {
        program = host.write_java ? host.write_java(job.units, name) : backends::java::program(job.units, name, host.java_options);
    } catch (const backends::java::Refused& e) {
        return {Verdict::Refused, e.what()};
    }
    const stdfs::path folder = job.work / "java";
    const stdfs::path classes = folder / "classes";
    fs::make_dirs(classes);
    const stdfs::path source = folder / (name + ".java");
    fs::write_file(source, as_bytes(program.source));
    const stdfs::path crt = jnj::runtime_classes(host);
    process::ProcessSpec javac;
    javac.argv = {fs::to_text(host.jdk.javac), "-nowarn", "-encoding", "UTF-8", "--release", "17", "-cp", fs::to_text(crt), "-d", fs::to_text(classes), fs::to_text(source)};
    javac.err = process::Capture::Merge;
    javac.timeout = std::chrono::seconds(300);
    const process::ProcessResult compiled = process::run(javac);
    if (compiled.exit_code != 0) return {Verdict::NoCompile, "javac: " + jnj::first_error(std::string(as_text(compiled.out)))};
    process::ProcessSpec jvm;
    jvm.argv = {fs::to_text(host.jdk.java), "-Xss64m", "-Dc.argv0=" + name, "-cp", fs::to_text(classes) + fs::kPathListSeparator + fs::to_text(crt), name};
    jvm.timeout = std::chrono::seconds(60);
    const process::ProcessResult ran = process::run(jvm);
    dj::Run run;
    run.ok = true;
    run.exit = ran.timed_out ? std::nullopt : std::optional<std::uint32_t>(ran.exit_code);
    run.out = std::string(as_text(ran.out));
    run.err = std::string(as_text(ran.err));
    const std::string::size_type gap = run.err.find("CodeBreaker gap: ");
    const Outcome o = job.compare(run);
    if (o.verdict == Verdict::Wrong && gap != std::string::npos) {   // the run reached a part the translator declined: a refusal, with that part's reason
        const std::string rest = run.err.substr(gap + 17);
        return {Verdict::Refused, "gap reached: " + rest.substr(0, rest.find('\n'))};
    }
    return o;
}

}  // namespace

std::vector<std::string> python_runs(const ir::Node& unit) {
    std::vector<std::string> out;
    const auto* u = ir::get<ir::Unit>(const_cast<ir::Node*>(&unit));
    if (u == nullptr) return out;
    for (ir::Node* t : u->types) {   // (the module's functions are the members of its class of kind "module")
        const auto* c = ir::get<ir::ClassDecl>(t);
        if (c == nullptr || c->kind.value_or("") != "module") continue;
        for (ir::Node* member : c->members) {
            const auto* m = ir::get<ir::MethodDecl>(member);
            if (m != nullptr && m->name && m->name->starts_with("run_")) out.push_back(*m->name);
        }
    }
    return out;
}

const std::vector<Adapter>& adapters() {
    static const std::vector<Adapter> table = {
        {"c", "java", {"cc"}, ca_java_c},
        {"cpp03", "java", {"cxx"}, ca_java_cpp03},
        {"c", "csharp", {"dotnet", "cc"}, ca_csharp_as_c},
        {"java", "csharp", {"dotnet", "jdk"}, ca_csharp_as_java},
        {"cpp17", "java", {"cxx"}, ca_java_cpp17},
        {"cpp17", "csharp", {"dotnet", "cxx"}, ca_csharp_cpp17},
        {"csharp", "java", {"dotnet"}, ca_java_csharp},
        {"csharp", "csharp", {"dotnet"}, ca_csharp_csharp},
        {"go", "java", {"go"}, ca_java_go},
        {"go", "c", {"go"}, ca_java_go},
        {"go", "csharp", {"go"}, ca_java_go},
        {"rust", "c", {"rustc"}, ca_java_rust},
        {"rust", "csharp", {"rustc"}, ca_java_rust},
        {"java", "c", {"jdk", "cc"}, ca_c_java},
        {"cpp17", "python", {"cxx"}, ca_python_cpp17},
        {"rust", "java", {"rustc"}, ca_java_rust},
        {"pascal", "java", {"fpc"}, ca_java_pascal},
        {"pascal", "csharp", {"fpc"}, ca_csharp_pascal},
        {"pascal", "c", {"fpc"}, ca_c_pascal},
        {"vbnet", "java", {"dotnet"}, ca_java_vbnet},
        {"vbnet", "csharp", {"dotnet"}, ca_csharp_vbnet},
        {"vbnet", "c", {"dotnet"}, ca_c_vbnet},
        {"vb6", "csharp", {"vb6"}, ca_csharp_vb6},
        {"vb6", "c", {"vb6"}, ca_c_vb6},
        {"objc", "java", {"clang"}, ca_java_objc},
        {"objc", "csharp", {"clang"}, ca_csharp_objc},
        {"objc", "c", {"clang"}, ca_c_objc},
        {"swift", "java", {"swiftc"}, ca_java_swift},
        {"swift", "csharp", {"swiftc"}, ca_csharp_swift},
        {"swift", "c", {"swiftc"}, ca_c_swift},
        {"scala", "java", {"jdk", "scalac"}, ca_java_scala},
        {"scala", "csharp", {"dotnet", "scalac"}, ca_csharp_scala},
        {"kotlin", "java", {"jdk", "kotlinc"}, ca_java_kotlin},
        {"kotlin", "csharp", {"dotnet", "kotlinc"}, ca_csharp_kotlin},
        {"fsharp", "csharp", {"dotnet"}, ca_csharp_fsharp},
        {"fsharp", "c", {"dotnet"}, ca_c_fsharp},
        {"d", "java", {"ldc2"}, ca_java_d},
        {"d", "csharp", {"ldc2"}, ca_csharp_d},
        {"d", "c", {"ldc2"}, ca_c_d},
        {"fortran", "java", {"gfortran"}, ca_java_fortran},
        {"fortran", "csharp", {"gfortran"}, ca_csharp_fortran},
        {"fortran", "c", {"gfortran"}, ca_c_fortran},
        {"ada", "java", {"gnatmake"}, ca_java_ada},
        {"ada", "csharp", {"gnatmake"}, ca_csharp_ada},
        {"ada", "c", {"gnatmake"}, ca_c_ada},
        {"zig", "java", {"zig"}, ca_java_zig},
        {"zig", "csharp", {"zig"}, ca_csharp_zig},
        {"zig", "c", {"zig"}, ca_c_zig},
    };
    return table;
}

}  // namespace cb::translate::conform
