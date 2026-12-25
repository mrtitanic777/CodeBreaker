// translate/translate_file.cpp -- see translate_file.hpp.
#include "conform/translate_file.hpp"

#include <algorithm>
#include <format>
#include <functional>
#include <sstream>

#include "core/arena.hpp"
#include "core/error.hpp"
#include "core/fs.hpp"
#include "core/parallel.hpp"
#include "core/tools.hpp"
#include "core/process.hpp"
#include "core/text.hpp"
#include "translate/judge_cs_cpp_command.hpp"
#include "translate/frontends/java/jar.hpp"
#include "translate/java/apimap.hpp"
#include "translate/frontends/java/frontend.hpp"
#include "dotnet/decompiler/csharp/l2_syntax_builder.hpp"
#include "java/backends/c_java.hpp"
#include "translate/backends/go.hpp"
#include "translate/backends/go_java.hpp"
#include "translate/backends/rust.hpp"
#include "translate/backends/rust_java.hpp"
#include "translate/backends/cpp17.hpp"
#include "translate/dotnet/judge.hpp"
#include "translate/program_judge.hpp"
#include "conform/pairs.hpp"
#include "translate/frontends/clang/lower.hpp"
#include "translate/frontends/csharp/frontend.hpp"
#include "translate/judge_py_cpp_command.hpp"
#include "conform/translate_file_managed.hpp"
#include "translate/rules/java_csharp.hpp"

namespace cb::translate::translate_file {

namespace stdfs = std::filesystem;
namespace dj = cb::translate::program_judge;
namespace dotnet_judge = cb::translate::dotnet::judge;
namespace ir = cb::translate::ir;
namespace cs = cb::dotnet::decompiler::csharp;   // the one C# back end: ILSpy's syntax tree and output visitor over L2

namespace {

// ---- what a judge's Score says ---------------------------------------------------------------------------------------------------------

// The verdict of a Score of judge-cs-cpp or judge-py-cpp (the steps lowers, writes, compiles, agrees; the detail says what stopped it).
Verdict tf_verdict_of(const translation_score::Score& score) {
    if (score.lowers && !*score.lowers) return score.detail.starts_with("front end:") ? Verdict::BadInput : Verdict::Refused;
    if (score.writes && !*score.writes) return Verdict::Refused;
    if (score.compiles && !*score.compiles) return Verdict::CompileFailed;
    if (score.agrees && *score.agrees) return Verdict::Agrees;
    if (score.agrees) return score.detail.starts_with("no-original") ? Verdict::BadInput : Verdict::Differs;
    return Verdict::BadInput;   // (a step that was not reached and no verdict: the original did not run)
}

// ---- what is handed over -------------------------------------------------------------------------------------------------------------------

void tf_copy(const stdfs::path& from, const stdfs::path& to, std::vector<stdfs::path>& files, const stdfs::path& out) {
    fs::make_dirs(to.parent_path());
    std::error_code ec;
    stdfs::copy_file(from, to, stdfs::copy_options::overwrite_existing, ec);
    if (ec) throw Error("cannot write " + fs::to_text(to) + ": " + ec.message());
    files.push_back(stdfs::relative(to, out));
}

// The runtime headers the translation includes, and the line that builds it.
void tf_write_cpp17(const stdfs::path& built_dir, const std::string& name, const std::vector<std::string>& headers, const std::vector<std::string>& sources,
                    const stdfs::path& out, Result& result) {
    const stdfs::path checkout = config::current().checkout_root();
    const stdfs::path runtime = checkout / "config" / "translate" / "runtime" / "cpp17";
    for (const std::string& s : sources) tf_copy(built_dir / s, out / s, result.files, out);
    for (const std::string& h : headers) tf_copy(runtime / h, out / "runtime" / h, result.files, out);
    const stdfs::path note = out / "BUILD.txt";
    fs::write_text(note, "The C++17 translation of " + name + ".\n\nIt builds with any C++17 compiler; the runtime it needs is in runtime/.\n\n"
                         "  g++ -std=c++17 -fwrapv -O1 -I runtime " + name + ".cpp -o " + name + "\n"
                         "  clang++ -std=c++17 -fwrapv -O1 -I runtime " + name + ".cpp -o " + name + "\n"
                         "  cl /std:c++17 /EHsc /utf-8 /bigobj /I runtime " + name + ".cpp\n");
    result.files.push_back(stdfs::relative(note, out));
}

// A Java program's C++17: the files of its classes in their package folders, the runtime header, and how to build them.
void tf_write_cpp17_program(const std::vector<backends::cpp17::File>& program, const std::string& name, const stdfs::path& out, Result& result) {
    const stdfs::path runtime = config::current().checkout_root() / "config" / "translate" / "runtime" / "cpp17";
    std::string sources;
    for (const backends::cpp17::File& f : program) {
        const stdfs::path to = out / fs::from_text(f.path);
        fs::make_dirs(to.parent_path());
        fs::write_text(to, f.text);
        result.files.push_back(stdfs::relative(to, out));
        if (to.extension() == ".cpp") sources += f.path + "\n";
    }
    tf_copy(runtime / "jrt.hpp", out / "runtime" / "jrt.hpp", result.files, out);
    const auto note = [&](const char* file, const std::string& text) {
        fs::write_text(out / file, text);
        result.files.push_back(stdfs::path(file));
    };
    note("sources.txt", sources);
    note("CMakeLists.txt", "cmake_minimum_required(VERSION 3.16)\nproject(" + name + " CXX)\n\nset(CMAKE_CXX_STANDARD 17)\nset(CMAKE_CXX_STANDARD_REQUIRED ON)\n"
                           "file(STRINGS sources.txt SOURCES)\nadd_executable(" + name + " ${SOURCES})\ntarget_include_directories(" + name + " PRIVATE runtime .)\n"
                           "if(MSVC)\n  target_compile_options(" + name + " PRIVATE /utf-8 /bigobj /permissive- /wd4244 /wd4267 /wd4018 /wd4146 /wd4309 /wd4305)\n"
                           "else()\n  target_compile_options(" + name + " PRIVATE -fwrapv -w -O1)\n  if(MINGW)\n    target_compile_options(" + name + " PRIVATE -Wa,-mbig-obj)\n  endif()\nendif()\n");
    note("BUILD.txt", "The C++17 translation of " + name + ".java.\n\nEach Java class is a header and a source (Foo.hpp, Foo.cpp) in the folder of its package, as the Java had it; jrt_program.hpp\n"
                      "declares every class, and main.cpp starts the program. It builds with any C++17 compiler; the runtime it needs is in runtime/.\n"
                      "The sources compile independently, so build them in parallel:\n\n"
                      "  cmake -S . -B build -DCMAKE_BUILD_TYPE=Release\n  cmake --build build --parallel\n\n"
                      "(a program of many classes builds faster with -DCMAKE_UNITY_BUILD=ON: a compiler then reads the runtime once for a batch of sources)\n\n"
                      "or with the compiler alone (sources.txt lists the .cpp files; this one compiles them one after the other):\n\n"
                      "  g++ -std=c++17 -fwrapv -O1 -I runtime -I . @sources.txt -o " + name + "\n"
                      "  clang++ -std=c++17 -fwrapv -O1 -I runtime -I . @sources.txt -o " + name + "\n"
                      "  cl /std:c++17 /EHsc /utf-8 /bigobj /MP /I runtime /I . @sources.txt\n");
}

// ---- C# -> C++17 -----------------------------------------------------------------------------------------------------------------------

Result tf_csharp_cpp17(const stdfs::path& input, const stdfs::path& out, const stdfs::path& work, const translation_score::Environment& environment) {
    const auto sdk = dotnet::Sdk::find();
    if (!sdk || !sdk->available()) throw Error("translating C# needs the .NET SDK (dotnet.exe with Roslyn and the targeting pack)");
    const auto cxx = host_cxx::find_cxx("");
    if (!cxx) throw Error("translating C# to C++17 needs a C++17 compiler (g++, clang++ or Visual Studio's cl): none found");
    const std::string name = fs::to_text(input.stem());
    const stdfs::path judged = work / "judge";
    const translation_score::Score score = judge_cs_cpp::judge_program(*sdk, environment, *cxx, name, {input}, judged);
    Result result;
    result.verdict = tf_verdict_of(score);
    result.detail = score.detail;
    if (result.verdict != Verdict::Agrees) return result;
    tf_write_cpp17(judged / "cpp", name, {"csrt.hpp", "coro.hpp"}, {name + ".cpp"}, out, result);
    result.checked = "The C# program and its C++17 translation printed the same output and exited with the same code.";
    return result;
}

// ---- C# -> C# (the round trip through the hub) ---------------------------------------------------------------------------------

Result tf_csharp_csharp(const stdfs::path& input, const stdfs::path& out, const stdfs::path& work, const translation_score::Environment& environment) {
    const auto sdk = dotnet::Sdk::find();
    if (!sdk || !sdk->available()) throw Error("translating C# needs the .NET SDK (dotnet.exe with Roslyn and the targeting pack)");
    const translation_score::Observer& watch = environment.observer;
    const auto translating = [&watch](std::uint64_t done, std::uint64_t total, std::string_view what) {
        if (watch.translating) watch.translating(done, total, what);
    };
    const auto checking = [&watch](std::uint64_t done, std::uint64_t total, std::string_view what) {
        if (watch.checking) watch.checking(done, total, what);
    };
    const stdfs::path checkout = environment.config.checkout_root();
    const stdfs::path judged = work / "judge";
    const frontends::csharp::Frontend frontend(*sdk, checkout / "config" / "translate" / "frontends" / "csharp" / "CsTreeDump.cs", environment.config.state());
    Arena arena;
    pairs::Pairs pairs{.sdk = *sdk, .csharp = frontend, .arena = arena};
    Result result;

    translating(0, 0, fs::to_text(input.filename()));
    frontends::csharp::Program program;
    try {
        program = pairs.units({input}, judged);
    } catch (const Error& e) {
        result.verdict = Verdict::BadInput;
        result.detail = std::string("front end: ") + e.what();
        return result;
    }
    if (!program.refused.empty()) {
        std::vector<std::string> why;
        for (const auto& r : program.refused) why.push_back(std::format("{} {}: {}", r.where, r.kind, r.why));
        result.verdict = Verdict::Refused;
        result.detail = "refused by the front end: " + text::join(why, "; ");
        return result;
    }
    std::uint64_t functions = 0;
    for (ir::Node* u : program.units)
        for (ir::Node* n : ir::walk(u))
            if (ir::get<ir::MethodDecl>(n) != nullptr) ++functions;
    translating(0, functions, {});
    cs::L2CSharpProgram written(program.units);
    const std::vector<stdfs::path> paths = written.write(judged / "cs");
    if (!written.ledger().empty()) {
        std::vector<std::string> why;
        for (const cs::L2Gap& g : written.ledger()) why.push_back(std::format("{} {}: {}", g.where, g.kind, g.why));
        result.verdict = Verdict::Refused;
        result.detail = "declined: " + text::join(why, "; ");
        return result;
    }
    translating(functions, functions, {});

    const dotnet_judge::CSharpToolchain tools = dotnet_judge::CSharpToolchain::of(*sdk);
    checking(0, 3, "Running the C# program");
    const dj::Run original = dotnet_judge::csharp(tools, {input}, judged / "run-orig");
    checking(1, 3, "Running the translation");
    const dj::Run translation = dotnet_judge::csharp(tools, paths, judged / "run-trans");
    checking(2, 3, "Comparing what both print");
    const dj::Judgement j = dj::compare(original, translation);
    checking(3, 3, {});
    result.detail = j.verdict == dj::Verdict::Equivalent ? std::string() : std::string(dj::word(j.verdict)) + ": " + j.detail;
    switch (j.verdict) {
        case dj::Verdict::Equivalent: result.verdict = Verdict::Agrees; break;
        case dj::Verdict::Divergent: result.verdict = Verdict::Differs; break;
        case dj::Verdict::Refused: result.verdict = Verdict::Refused; break;
        case dj::Verdict::NoCompile: result.verdict = Verdict::CompileFailed; break;
        case dj::Verdict::NoOriginal: result.verdict = Verdict::BadInput; break;
    }
    if (result.verdict != Verdict::Agrees) return result;
    for (const stdfs::path& p : paths) tf_copy(p, out / p.filename(), result.files, out);
    result.checked = "The C# program and the C# written from it printed the same output and exited with the same code.";
    return result;
}

// ---- Python -> C++17 ---------------------------------------------------------------------------------------------------------------------

Result tf_python_cpp17(const stdfs::path& input, const stdfs::path& out, const stdfs::path& work, const translation_score::Environment& environment) {
    const auto cxx = host_cxx::find_cxx("");
    if (!cxx) throw Error("translating Python to C++17 needs a C++17 compiler (g++, clang++ or Visual Studio's cl): none found");
    const std::string name = fs::to_text(input.stem());
    const stdfs::path judged = work / "judge";
    const translation_score::Score score = judge_py_cpp::judge_module(environment, *cxx, input, judged);
    Result result;
    result.verdict = tf_verdict_of(score);
    result.detail = score.detail;
    if (score.detail == "no run_* function")
        result.detail = "this module has no run_* function. CodeBreaker proves a Python translation by running the module's zero-argument run_* functions "
                        "in CPython and in the C++, and comparing their answers; with none there is nothing to compare";
    if (result.verdict != Verdict::Agrees) return result;
    tf_write_cpp17(judged / "cpp", name, {"py.hpp", "py_json.hpp", "py_os.hpp", "py_settings.hpp", "py_stdlib.hpp", "py_unicode.hpp", "py_unicode_print.hpp", "coro.hpp"},
                   {name + ".hpp", name + ".cpp"}, out, result);
    result.checked = "CPython and the C++17 translation gave the same answer for every run_* function of the module.";
    return result;
}

// ---- Java -> C ---------------------------------------------------------------------------------------------------------------------------------

// The top-level class of the file whose main runs: the one named for the file, else the only one with a main. Empty when that does not settle it.
struct JavaMain {
    std::string simple, binary;   // as the C program's JRT_MAIN names it, and as the JVM does
    std::size_t found = 0;
};

JavaMain tf_java_main(std::span<ir::Node* const> units, const std::string& stem) {
    JavaMain chosen, named;
    for (ir::Node* node : units) {
        const auto* unit = ir::get<ir::Unit>(node);
        if (unit == nullptr) continue;
        for (ir::Node* type : unit->types) {
            const auto* cls = ir::get<ir::ClassDecl>(type);
            if (cls == nullptr || !cls->name) continue;
            const bool has_main = std::any_of(cls->members.begin(), cls->members.end(), [](ir::Node* member) {
                const auto* m = ir::get<ir::MethodDecl>(member);
                return m != nullptr && m->name == "main" && m->sym && m->sym->is_static && m->params.size() == 1;
            });
            if (!has_main) continue;
            ++chosen.found;
            const std::string binary = unit->package && !unit->package->empty() ? *unit->package + "." + *cls->name : *cls->name;
            chosen.simple = *cls->name;
            chosen.binary = binary;
            if (*cls->name == stem) named = JavaMain{*cls->name, binary, 1};
        }
    }
    if (!named.simple.empty()) return named;
    if (chosen.found > 1) chosen.simple.clear();
    return chosen;
}

// The folder a Java file's package starts in: its own, or as many above it as the file's `package` line has names.
stdfs::path tf_java_root(const stdfs::path& file) {
    stdfs::path root = stdfs::absolute(file).parent_path();
    std::istringstream lines(fs::read_text(file));
    for (std::string line; std::getline(lines, line);) {
        const std::string_view trimmed = text::trim(line);
        if (trimmed.starts_with("import ") || trimmed.find(" class ") != std::string_view::npos || trimmed.starts_with("class ")) break;
        if (!trimmed.starts_with("package ")) continue;
        const std::size_t levels = 1 + static_cast<std::size_t>(std::count(trimmed.begin(), trimmed.end(), '.'));
        for (std::size_t i = 0; i < levels; ++i) root = root.parent_path();
        break;
    }
    return root;
}

// The name on a Java file's `package` line, empty for none.
std::string tf_java_package(const stdfs::path& file) {
    std::istringstream lines(fs::read_text(file));
    for (std::string line; std::getline(lines, line);) {
        const std::string_view trimmed = text::trim(line);
        if (trimmed.starts_with("import ") || trimmed.starts_with("class ") || trimmed.find(" class ") != std::string_view::npos) break;
        if (trimmed.starts_with("package ")) return std::string(text::trim(trimmed.substr(8), " \t;"));
    }
    return {};
}

// A file whose folder does not spell its package: javac cannot find its classes by path, so the files beside it in the same package are named.
std::vector<std::string> tf_java_flat_siblings(const stdfs::path& file) {
    const std::string package = tf_java_package(file);
    if (package.empty()) return {};
    std::string spelled = package;
    std::replace(spelled.begin(), spelled.end(), '.', '/');
    const stdfs::path folder = stdfs::absolute(file).parent_path();
    if (folder.generic_string().ends_with("/" + spelled)) return {};
    std::vector<std::string> out;
    for (const auto& entry : stdfs::directory_iterator(folder)) {
        if (entry.path().extension() != ".java" || entry.path().filename() == file.filename()) continue;
        if (tf_java_package(entry.path()) == package) out.push_back(fs::to_text(entry.path()));
    }
    std::sort(out.begin(), out.end());
    return out;
}

// The source files javac read, from its -verbose log: the file itself and every class of the program it reached through -sourcepath.
std::vector<stdfs::path> tf_java_read(std::string_view log) {
    static constexpr std::string_view kStart = "[parsing started ";
    std::vector<stdfs::path> out;
    for (std::size_t at = log.find(kStart); at != std::string_view::npos; at = log.find(kStart, at + 1)) {
        const std::size_t open = log.find('[', at + 1);
        const std::size_t close = log.find("]]", at);
        if (open == std::string_view::npos || close == std::string_view::npos || open > close) continue;
        const std::string_view named = log.substr(open + 1, close - open - 1);
        const std::size_t joint = named.rfind(':');   // (a file found on the source path is written `folder:relative/path`)
        if (joint != std::string_view::npos && joint > 1) out.push_back(fs::from_text(std::string(named.substr(0, joint))) / fs::from_text(std::string(named.substr(joint + 1))));
        else out.push_back(fs::from_text(std::string(named)));
    }
    return out;
}

// javac's log without its -verbose lines.
std::string tf_java_errors(std::string_view log) {
    std::string out;
    for (std::size_t at = 0; at < log.size();) {
        const std::size_t end = std::min(log.find('\n', at), log.size());
        const std::string_view line = log.substr(at, end - at);
        if (!line.starts_with("[")) {
            out.append(line);
            out.push_back('\n');
        }
        at = end + 1;
    }
    return out;
}

// A built program run, as the judge compares it.
dj::Run tf_java_run(process::ProcessSpec spec) {
    spec.timeout = dj::kTimeout;
    const process::ProcessResult ran = process::run(spec);
    if (ran.timed_out) return {.ok = true, .log = "it did not finish in two minutes"};
    return {.ok = true, .exit = ran.exit_code, .out = text::sanitize_utf8(as_text(ran.out)), .err = text::sanitize_utf8(as_text(ran.err))};
}

// ---- C -> Go and Rust ---------------------------------------------------------------------------------------------------------------------------

// The C program is built with clang and run; clang's AST of it is lowered to L2, written as Go by the Go back end's C rule set, built with go and run; only a
// translation that prints what the C program prints and exits as it does is handed over.
Result tf_c_native(const std::string& to, const stdfs::path& input, const stdfs::path& out, const stdfs::path& work, const translation_score::Environment&) {
    const stdfs::path clang = tools::clang().value_or("clang");
    std::error_code ec;
    const std::string name = fs::to_text(input.stem());
    const stdfs::path judged = work / "judge";
    fs::make_dirs(judged);
    Result result;
    const auto run_text = [](process::ProcessSpec spec) {
        spec.timeout = std::chrono::seconds(120);
        return process::run(spec);
    };
    process::ProcessSpec build_c;
    build_c.argv = {fs::to_text(clang), "-std=c11", "-fwrapv", "-O1", "-w", fs::to_text(input), "-o", fs::to_text(judged / "original.exe")};
    build_c.err = process::Capture::Merge;
    const process::ProcessResult built_c = run_text(build_c);
    if (built_c.exit_code != 0) {
        result.verdict = Verdict::BadInput;
        result.detail = "front end: clang: " + text::sanitize_utf8(as_text(built_c.out)).substr(0, 400);
        return result;
    }
    process::ProcessSpec dump;
    dump.argv = {fs::to_text(clang), "-std=c11", "-Wno-everything", "-Xclang", "-ast-dump=json", "-fsyntax-only", fs::to_text(input)};
    const process::ProcessResult tree = run_text(dump);
    Arena arena;
    frontends::clang::Options options;
    options.main_path = fs::to_text(input);
    std::vector<ir::Node*> units = {frontends::clang::lower_text(arena, std::string(tree.out.begin(), tree.out.end()), options).unit};
    std::optional<stdfs::path> translated_exe;
    std::string why;
    if (to == "go") {
        const backends::go::Built built = backends::go::build(arena, units, judged / "go");
        translated_exe = built.exe;
        why = built.why;
    } else {
        const backends::rust::Built built = backends::rust::build(arena, units, judged / "rust");
        translated_exe = built.exe;
        why = built.why;
    }
    if (!translated_exe) {
        result.verdict = why.starts_with("Decline:") ? Verdict::Refused : Verdict::CompileFailed;
        result.detail = why;
        return result;
    }
    const auto run_one = [&](const stdfs::path& exe) {
        process::ProcessSpec spec;
        spec.argv = {fs::to_text(exe)};
        const process::ProcessResult ran = run_text(spec);
        std::string text = text::sanitize_utf8(as_text(ran.out));
        for (std::size_t at; (at = text.find("\r\n")) != std::string::npos;) text.erase(at, 1);   // (a C program's text mode)
        return std::pair<std::uint32_t, std::string>{ran.exit_code, std::move(text)};
    };
    const auto original = run_one(judged / "original.exe");
    const auto translation = run_one(*translated_exe);
    if (original != translation) {
        result.verdict = Verdict::Differs;
        result.detail = original.first != translation.first ? std::format("the program exited with {} and its translation with {}", original.first, translation.first)
                                                            : "the program and its translation print different text";
        return result;
    }
    result.verdict = Verdict::Agrees;
    const stdfs::path note = out / "BUILD.txt";
    if (to == "go") {
        tf_copy(judged / "go" / "program.go", out / (name + ".go"), result.files, out);
        tf_copy(judged / "go" / "go.mod", out / "go.mod", result.files, out);
        for (const stdfs::directory_entry& e : stdfs::directory_iterator(judged / "go" / "crt"))
            if (e.path().extension() == ".go") tf_copy(e.path(), out / "crt" / e.path().filename(), result.files, out);
        fs::write_text(note, "The Go translation of " + name + ".c.\n\n" + "It builds with Go 1.21 or later and nothing else; the runtime it imports is in crt/.\n\n  go build -o " + name + " " + name + ".go");
    } else {
        tf_copy(judged / "rust" / "program.rs", out / (name + ".rs"), result.files, out);
        tf_copy(judged / "rust" / "runtime" / "crt.rs", out / "runtime" / "crt.rs", result.files, out);
        fs::write_text(note, "The Rust translation of " + name + ".c.\n\n" + "It builds with rustc (edition 2021); the runtime it includes is in runtime/.\n\n  rustc --edition 2021 -O " + name + ".rs -o " + name + "");
    }
    result.files.push_back(stdfs::relative(note, out));
    result.checked = std::string("The C program and its ") + (to == "go" ? "Go" : "Rust") + " translation printed the same output and exited with the same code.";
    return result;
}

// Java as C, C++17 or C#: the program and its translation are both run, and only a translation that does what the program does is handed over.
Result tf_java(const std::string& to, const stdfs::path& input, const stdfs::path& out, const stdfs::path& work, const translation_score::Environment& environment) {
    const auto java = java::jar::find_java({});
    if (!java) throw Error("translating Java needs a JDK (java and javac): none found");
    const stdfs::path javac = java->parent_path() / (java->extension() == ".exe" ? "javac.exe" : "javac");
    if (!stdfs::is_regular_file(javac)) throw Error("translating Java needs a JDK: no javac beside " + fs::to_text(*java));
    const translation_score::Observer& watch = environment.observer;
    const auto translating = [&watch](std::uint64_t done, std::uint64_t total, std::string_view what) {
        if (watch.translating) watch.translating(done, total, what);
    };
    const auto checking = [&watch](std::uint64_t done, std::uint64_t total, std::string_view what) {
        if (watch.checking) watch.checking(done, total, what);
    };
    const std::string name = fs::to_text(input.stem());
    const stdfs::path judged = work / "judge";
    const stdfs::path sources = judged / "src";
    fs::make_dirs(sources);
    Result result;

    translating(0, 0, fs::to_text(input.filename()));
    // the original first: a program javac refuses has nothing to be compared with. The classes it uses are found beside it, as javac finds them
    const std::vector<std::string> flat = tf_java_flat_siblings(input);
    const stdfs::path root = flat.empty() ? tf_java_root(input) : stdfs::absolute(input).parent_path();
    process::ProcessSpec compile;
    compile.argv = {fs::to_text(javac), "-nowarn", "-verbose", "-encoding", "UTF-8", "-sourcepath", fs::to_text(root), "-d", fs::to_text(judged / "classes"),
                    fs::to_text(stdfs::absolute(input))};
    compile.argv.insert(compile.argv.end(), flat.begin(), flat.end());
    compile.err = process::Capture::Merge;
    compile.timeout = std::chrono::seconds(300);
    const process::ProcessResult compiled = process::run(compile);
    const std::string compile_log = text::sanitize_utf8(as_text(compiled.out));
    if (compiled.exit_code != 0) {
        result.verdict = Verdict::BadInput;
        result.detail = "front end: javac: " + tf_java_errors(compile_log).substr(0, 400);
        return result;
    }
    std::vector<stdfs::path> read = tf_java_read(compile_log);
    if (read.empty()) read.push_back(stdfs::absolute(input));
    for (const stdfs::path& file : read) {
        const stdfs::path relative = file.lexically_relative(root);
        const stdfs::path copy = sources / (relative.empty() || *relative.begin() == ".." ? file.filename() : relative);
        fs::make_dirs(copy.parent_path());
        fs::write_file(copy, fs::read_file(file));
    }
    Arena arena;
    const java::frontend::DumpTools tools{*java, javac, environment.config.checkout_root() / "config" / "translate" / "frontends" / "java" / "TreeDump.java",
                                          environment.config.state(), {},
                                          environment.config.checkout_root() / "config" / "translate" / "frontends" / "java" / "library"};
    std::vector<ir::Node*> units = java::frontend::lower_program(arena, sources, tools);
    const JavaMain main_class = tf_java_main(units, name);
    if (main_class.simple.empty()) {
        result.verdict = Verdict::BadInput;
        result.detail = main_class.found == 0 ? "this file has no main method. CodeBreaker proves a Java translation by running the program and its translation, "
                                                "and comparing what they print; with no main there is nothing to run"
                                              : "this file has several classes with a main and none named for the file, so which one to run is not known";
        return result;
    }
    // write and build the translation; `run_it` then runs it
    std::function<dj::Run()> run_it;
    std::vector<stdfs::path> csharp_files;
    std::vector<backends::cpp17::File> cpp_files;
    const auto native_run = [&main_class](const stdfs::path& exe) {
        process::ProcessSpec native;
        native.argv = {fs::to_text(exe)};
        native.env["JRT_MAIN"] = main_class.simple;
        return tf_java_run(std::move(native));
    };
    backends::c_java::Built c_built;   // (the files of the C translation, handed over once it agrees)
    if (to == "c") {
        c_built = backends::c_java::build(arena, units, judged / "c");
        if (!c_built.exe) {
            result.verdict = c_built.why.starts_with("Decline:") ? Verdict::Refused : Verdict::CompileFailed;
            result.detail = c_built.why;
            return result;
        }
        run_it = [&native_run, exe = *c_built.exe] { return native_run(exe); };
    } else if (to == "rust") {
        backends::rust_java::BuildOptions options;
        options.main = text::replace_all(main_class.binary, "$", ".");
        const backends::rust_java::Built built = backends::rust_java::build(arena, units, judged / "rust", options);
        if (!built.exe) {
            result.verdict = built.why.starts_with("Decline:") ? Verdict::Refused : Verdict::CompileFailed;
            result.detail = built.why;
            return result;
        }
        run_it = [&native_run, exe = *built.exe] { return native_run(exe); };
    } else if (to == "go") {
        backends::go_java::BuildOptions options;
        options.main = text::replace_all(main_class.binary, "$", ".");
        const backends::go_java::Built built = backends::go_java::build(arena, units, judged / "go", options);
        if (!built.exe) {
            result.verdict = built.why.starts_with("Decline:") ? Verdict::Refused : Verdict::CompileFailed;
            result.detail = built.why;
            return result;
        }
        run_it = [&native_run, exe = *built.exe] { return native_run(exe); };
    } else if (to == "cpp17") {
        const auto cxx = host_cxx::find_cxx("");
        if (!cxx) throw Error("translating Java to C++17 needs a C++17 compiler (g++, clang++ or Visual Studio's cl): none found");
        try {
            const native_l2::Library library = native_l2::Library::builtin();
            cpp_files = backends::cpp17::program_files(library, arena, units);
        } catch (const backends::cpp17::Decline& declined) {
            result.verdict = Verdict::Refused;
            result.detail = std::string("Decline: ") + declined.what();
            return result;
        }
        // a header and a source for each Java class: the sources are compiled side by side, one compiler for each
        const stdfs::path folder = judged / "cpp";
        const std::vector<stdfs::path> cpp_sources = backends::cpp17::write_files(cpp_files, folder);
        const stdfs::path exe = folder / (name + ".exe");
        std::string log;
        const unsigned jobs = static_cast<unsigned>(parallel::workers());
        if (!host_cxx::build_sources(*cxx, backends::cpp17::runtime_dir(), folder, cpp_sources, exe, log, jobs)) {
            result.verdict = Verdict::CompileFailed;
            result.detail = dj::first_errors(log);
            return result;
        }
        run_it = [&native_run, exe] { return native_run(exe); };
    } else {
        const auto sdk = dotnet::Sdk::find();
        if (!sdk || !sdk->available()) throw Error("translating Java to C# needs the .NET SDK (dotnet.exe with Roslyn and the targeting pack)");
        for (ir::Node* unit : units) ir::get<ir::Unit>(unit)->lang = "java";
        const java::apimap::Registry registry = java::apimap::Registry::load(backends::cpp17::api_maps_dir());
        cs::L2CSharpOptions options;   // Java's library through the rule set java (translate/rules/java_csharp)
        options.restate_java = rules::java_csharp::csharp_restater(registry);
        options.runtime_dir = environment.config.checkout_root() / "config" / "translate" / "dotnet" / "runtime";
        cs::L2CSharpProgram written(units, options);
        csharp_files = written.write(judged / "cs");
        std::vector<std::string> why;
        for (const cs::L2Gap& g : written.ledger()) why.push_back(std::format("{} {}: {}", g.where, g.kind, g.why));
        for (ir::Node* unit : units)
            for (ir::Node* n : ir::unsupported(unit)) why.push_back(ir::get<ir::Unsupported>(n)->raw.value_or("a construct the front end does not read"));
        if (!why.empty()) {
            result.verdict = Verdict::Refused;
            result.detail = "declined: " + text::join(why, "; ");
            return result;
        }
        const dj::Run csharp_run = dotnet_judge::csharp(dotnet_judge::CSharpToolchain::of(*sdk), csharp_files, judged / "run-trans", {.main = main_class.binary});
        run_it = [csharp_run] { return csharp_run; };
    }
    translating(1, 1, {});

    checking(0, 3, "Running the Java program");
    process::ProcessSpec jvm;
    // A deep stack, as the other Java judges give it: the default main-thread stack is the machine's (a Linux runner's
    // overflows on Deep.java's 9,000-deep recursion), and the original must not fail where the translation does not.
    jvm.argv = {fs::to_text(*java), "-Xss64m", "-Dfile.encoding=UTF-8", "-Dstdout.encoding=UTF-8", "-cp", fs::to_text(judged / "classes"), main_class.binary};
    const dj::Run original = tf_java_run(std::move(jvm));
    checking(1, 3, "Running the translation");
    const dj::Run translation = run_it();
    checking(2, 3, "Comparing what both print");
    const dj::Judgement j = dj::compare(original, translation);
    checking(3, 3, {});
    switch (j.verdict) {
        case dj::Verdict::Equivalent: result.verdict = Verdict::Agrees; break;
        case dj::Verdict::Divergent: result.verdict = Verdict::Differs; break;
        case dj::Verdict::Refused: result.verdict = Verdict::Refused; break;
        case dj::Verdict::NoCompile: result.verdict = Verdict::CompileFailed; break;
        case dj::Verdict::NoOriginal: result.verdict = Verdict::BadInput; break;
    }
    if (result.verdict != Verdict::Agrees) {
        result.detail = std::string(dj::word(j.verdict)) + ": " + j.detail;
        return result;
    }

    if (to == "c") {
        for (const stdfs::path& file : backends::c_java::install(c_built, name, out)) result.files.push_back(file);
    } else if (to == "rust") {
        tf_copy(judged / "rust" / "program.rs", out / (name + ".rs"), result.files, out);
        tf_copy(judged / "rust" / "runtime" / "jrt.rs", out / "runtime" / "jrt.rs", result.files, out);
        const stdfs::path note = out / "BUILD.txt";
        fs::write_text(note, "The Rust translation of " + name + ".java.\n\nIt builds with rustc (edition 2021); the runtime it includes is in runtime/.\n\n"
                             "  rustc --edition 2021 -O " + name + ".rs -o " + name + "\n");
        result.files.push_back(stdfs::relative(note, out));
    } else if (to == "go") {
        tf_copy(judged / "go" / "program.go", out / (name + ".go"), result.files, out);
        tf_copy(judged / "go" / "go.mod", out / "go.mod", result.files, out);
        for (const stdfs::directory_entry& e : stdfs::directory_iterator(judged / "go" / "jrt"))
            if (e.path().extension() == ".go") tf_copy(e.path(), out / "jrt" / e.path().filename(), result.files, out);
        const stdfs::path note = out / "BUILD.txt";
        fs::write_text(note, "The Go translation of " + name + ".java.\n\nIt builds with Go 1.21 or later and nothing else; the runtime it imports is in jrt/.\n\n"
                             "  go build -o " + name + " " + name + ".go\n");
        result.files.push_back(stdfs::relative(note, out));
    } else if (to == "cpp17") {
        tf_write_cpp17_program(cpp_files, name, out, result);
    } else {
        for (const stdfs::path& p : csharp_files) tf_copy(p, out / p.filename(), result.files, out);
    }
    const std::string_view language = to == "c" ? "C" : to == "rust" ? "Rust" : to == "go" ? "Go" : to == "cpp17" ? "C++17" : "C#";
    result.checked = std::format("The Java program and its {} translation printed the same output and exited with the same code.", language);
    return result;
}

}  // namespace

bool can_run(const capability::Path& path) {
    return can_run_managed(path) || (path.from == "c" && (path.to == "go" || path.to == "rust")) || (path.from == "csharp" && (path.to == "cpp17" || path.to == "csharp")) || (path.from == "python" && path.to == "cpp17") ||
           (path.from == "java" && (path.to == "c" || path.to == "cpp17" || path.to == "csharp" || path.to == "rust" || path.to == "go"));
}

Result run(const capability::Path& path, const stdfs::path& input, const stdfs::path& out, const stdfs::path& work, const translation_score::Environment& environment) {
    const stdfs::path absolute_input = stdfs::absolute(input);
    const stdfs::path absolute_work = stdfs::absolute(work);
    fs::make_dirs(absolute_work);
    fs::make_dirs(out);
    Result result;
    if (can_run_managed(path)) return run_managed(path, absolute_input, out, absolute_work, environment);
    if (path.from == "csharp" && path.to == "cpp17") result = tf_csharp_cpp17(absolute_input, out, absolute_work, environment);
    else if (path.from == "csharp" && path.to == "csharp") result = tf_csharp_csharp(absolute_input, out, absolute_work, environment);
    else if (path.from == "python" && path.to == "cpp17") result = tf_python_cpp17(absolute_input, out, absolute_work, environment);
    else if (path.from == "java" && (path.to == "c" || path.to == "cpp17" || path.to == "csharp" || path.to == "rust" || path.to == "go")) result = tf_java(path.to, absolute_input, out, absolute_work, environment);
    else if (path.from == "c" && (path.to == "go" || path.to == "rust")) result = tf_c_native(path.to, absolute_input, out, absolute_work, environment);
    else throw Error("no way to translate " + path.from + " to " + path.to + " is wired");
    if (result.verdict != Verdict::Agrees) result.files.clear();
    return result;
}

}  // namespace cb::translate::translate_file
