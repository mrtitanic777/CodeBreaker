// translate/translate_file_managed.cpp -- see translate_file_managed.hpp.
#include "conform/translate_file_managed.hpp"

#include <format>
#include <functional>

#include "base/shipped.hpp"
#include "core/arena.hpp"
#include "core/error.hpp"
#include "core/json.hpp"
#include "core/fs.hpp"
#include "core/process.hpp"
#include "core/text.hpp"
#include "core/tools.hpp"
#include "java/production.hpp"
#include "dotnet_client/dotnet_client.hpp"
#include "java/backends/c_java.hpp"
#include "translate/backends/go.hpp"
#include "translate/backends/rust.hpp"
#include "translate/backends/java_l2.hpp"
#include "translate/dotnet/judge.hpp"
#include "translate/java_judge.hpp"
#include "translate/program_judge.hpp"
#include "conform/pairs.hpp"
#include "translate/frontends/csharp/frontend.hpp"
#include "java/judge_c_java_command.hpp"
#include "translate/judge_native_jvm.hpp"
#include "translate/frontends/python/methods.hpp"
#include "translate/frontends/python/package.hpp"
#include "translate/rules/c_csharp.hpp"
#include "translate/rules/python_java.hpp"
#include "translate/rules/csharp_java.hpp"
#include "translate/capability.hpp"

namespace cb::translate::translate_file {

namespace stdfs = std::filesystem;
namespace dj = cb::translate::program_judge;
namespace dotnet_judge = cb::translate::dotnet::judge;
namespace java_judge = cb::translate::java_judge;
namespace ir = cb::translate::ir;

namespace {

// The class whose static main(String[]) the translated program starts in: its simple name and its qualified one.
struct MainClass {
    std::string simple, binary;
};

MainClass find_main(std::span<ir::Node* const> units) {
    for (ir::Node* node : units) {
        const auto* unit = ir::get<ir::Unit>(node);
        if (unit == nullptr) continue;
        for (ir::Node* type : unit->types) {
            const auto* cls = ir::get<ir::ClassDecl>(type);
            if (cls == nullptr || !cls->name) continue;
            for (ir::Node* member : cls->members) {
                const auto* m = ir::get<ir::MethodDecl>(member);
                if (m != nullptr && m->name == "main" && m->sym && m->sym->is_static && m->params.size() == 1)
                    return {*cls->name, unit->package && !unit->package->empty() ? *unit->package + "." + *cls->name : *cls->name};
            }
        }
    }
    return {};
}

dj::Run run_native(process::ProcessSpec spec) {
    spec.timeout = dj::kTimeout;
    const process::ProcessResult ran = process::run(spec);
    if (ran.timed_out) return {.ok = true, .log = "it did not finish in two minutes"};
    return {.ok = true, .exit = ran.exit_code, .out = text::sanitize_utf8(as_text(ran.out)), .err = text::sanitize_utf8(as_text(ran.err))};
}

void copy_out(const stdfs::path& from, const stdfs::path& to, Result& result, const stdfs::path& out) {
    fs::make_dirs(to.parent_path());
    fs::write_file(to, fs::read_file(from));
    result.files.push_back(stdfs::relative(to, out));
}

Result csharp_to(const std::string& to, const stdfs::path& input, const stdfs::path& out, const stdfs::path& work, const translation_score::Environment& environment) {
    const auto sdk = dotnet::Sdk::find();
    if (!sdk || !sdk->available()) throw Error("translating C# needs the .NET SDK (dotnet.exe with Roslyn and the targeting pack)");
    const auto java = java::production::find_java(config::current());
    if (to == "java" && !java) throw Error("translating C# to Java needs a JDK (java and javac): none found");
    const translation_score::Observer& watch = environment.observer;
    const auto translating = [&watch](std::uint64_t done, std::uint64_t total, std::string_view what) {
        if (watch.translating) watch.translating(done, total, what);
    };
    const auto checking = [&watch](std::uint64_t done, std::uint64_t total, std::string_view what) {
        if (watch.checking) watch.checking(done, total, what);
    };
    const std::string name = fs::to_text(input.stem());
    const stdfs::path checkout = environment.config.checkout_root();
    const stdfs::path judged = work / "judge";
    const frontends::csharp::Frontend frontend(*sdk, shipped::on_disk(checkout / "config" / "translate" / "frontends" / "csharp" / "CsTreeDump.cs"), environment.config.state());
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

    // the rule set csharp: C# restated as Java-shaped L2
    rules::csharp_java::Result lowered = rules::csharp_java::lower(arena, program.units);
    if (!lowered.declined.empty()) {
        result.verdict = Verdict::Refused;
        result.detail = "declined: " + text::join(lowered.declined, "; ");
        return result;
    }
    const MainClass main_class = find_main(lowered.units);
    if (main_class.simple.empty()) {
        result.verdict = Verdict::BadInput;
        result.detail = "this file has no Main method. CodeBreaker proves a translation by running the program and its translation, and comparing what they "
                        "print; with no Main there is nothing to run";
        return result;
    }

    std::function<dj::Run()> run_it;
    std::vector<backends::java_l2::File> java_files;
    backends::c_java::Built c_built;
    if (to == "java") {
        try {
            java_files = backends::java_l2::files(lowered.units);
        } catch (const backends::java_l2::Decline& d) {
            result.verdict = Verdict::Refused;
            result.detail = std::string("declined: ") + d.what();
            return result;
        }
        const stdfs::path src = judged / "java" / "src";
        fs::make_dirs(src);
        for (const backends::java_l2::File& f : java_files) fs::write_text(src / fs::from_text(f.path), f.text);
        const stdfs::path javac = java->parent_path() / (java->extension() == ".exe" ? "javac.exe" : "javac");
        const java_judge::Jdk jdk{javac, *java};
        const std::string main = main_class.binary;
        run_it = [jdk, src, main, judged] { return java_judge::java(jdk, src, main, judged / "java" / "run"); };
    } else if (to == "go" || to == "rust") {
        std::optional<stdfs::path> exe;
        std::string why;
        const std::string main_name = text::replace_all(main_class.binary, "$", ".");
        if (to == "go") {
            backends::go::BuildOptions options;
            options.main = main_name;
            const backends::go::Built built = backends::go::build(arena, lowered.units, judged / "go", options);
            exe = built.exe;
            why = built.why;
        } else {
            backends::rust::BuildOptions options;
            options.main = main_name;
            const backends::rust::Built built = backends::rust::build(arena, lowered.units, judged / "rust", options);
            exe = built.exe;
            why = built.why;
        }
        if (!exe) {
            result.verdict = why.starts_with("Decline:") ? Verdict::Refused : Verdict::CompileFailed;
            result.detail = why;
            return result;
        }
        run_it = [exe = *exe] {
            process::ProcessSpec native;
            native.argv = {fs::to_text(exe)};
            return run_native(std::move(native));
        };
    } else {
        c_built = backends::c_java::build(arena, lowered.units, judged / "c");
        if (!c_built.exe) {
            result.verdict = c_built.why.starts_with("Decline:") ? Verdict::Refused : Verdict::CompileFailed;
            result.detail = c_built.why;
            return result;
        }
        run_it = [exe = *c_built.exe, simple = main_class.simple] {
            process::ProcessSpec native;
            native.argv = {fs::to_text(exe)};
            native.env["JRT_MAIN"] = simple;
            return run_native(std::move(native));
        };
    }
    translating(functions, functions, {});

    checking(0, 3, "Running the C# program");
    const dotnet_judge::CSharpToolchain tools = dotnet_judge::CSharpToolchain::of(*sdk);
    const dj::Run original = dotnet_judge::csharp(tools, {input}, judged / "run-orig");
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
    if (to == "java") {
        for (const backends::java_l2::File& f : java_files) copy_out(judged / "java" / "src" / fs::from_text(f.path), out / fs::from_text(f.path), result, out);
        const stdfs::path note = out / "BUILD.txt";
        fs::write_text(note, "The Java translation of " + name + ".cs.\n\nIt builds with a JDK (Java 17 or later); the files are in the folders of their packages.\n\n"
                             "  javac -d classes $(find . -name '*.java')\n  java -cp classes " + main_class.binary + "\n");
        result.files.push_back(stdfs::relative(note, out));
    } else if (to == "go") {
        copy_out(judged / "go" / "program.go", out / (name + ".go"), result, out);
        copy_out(judged / "go" / "go.mod", out / "go.mod", result, out);
        for (const stdfs::directory_entry& e : stdfs::directory_iterator(judged / "go" / "jrt"))
            if (e.path().extension() == ".go") copy_out(e.path(), out / "jrt" / e.path().filename(), result, out);
    } else if (to == "rust") {
        copy_out(judged / "rust" / "program.rs", out / (name + ".rs"), result, out);
        copy_out(judged / "rust" / "runtime" / "jrt.rs", out / "runtime" / "jrt.rs", result, out);
    } else {
        for (const stdfs::path& file : backends::c_java::install(c_built, name, out)) result.files.push_back(file);
    }
    result.checked = std::format("The C# program and its {} translation printed the same output and exited with the same code.", to == "java" ? "Java" : to == "go" ? "Go" : to == "rust" ? "Rust" : "C");
    return result;
}

// ---- C as C# ---------------------------------------------------------------------------------------------------------------------------

namespace jnj = cb::translate::judge_native_jvm;
namespace cs = cb::dotnet_client;   // the one C# back end, in DotNet.dll

// The text of what a native program printed, as the judge compares it.
dj::Run as_run(const jnj::Run& run) {
    dj::Run out;
    out.ok = true;
    if (run.exit_code) out.exit = static_cast<std::uint32_t>(*run.exit_code);
    out.out = text::sanitize_utf8(as_text(run.out));
    out.err = text::sanitize_utf8(as_text(run.err));
    return out;
}

Result verdict_of(const dj::Judgement& j) {
    Result result;
    switch (j.verdict) {
        case dj::Verdict::Equivalent: result.verdict = Verdict::Agrees; break;
        case dj::Verdict::Divergent: result.verdict = Verdict::Differs; break;
        case dj::Verdict::Refused: result.verdict = Verdict::Refused; break;
        case dj::Verdict::NoCompile: result.verdict = Verdict::CompileFailed; break;
        case dj::Verdict::NoOriginal: result.verdict = Verdict::BadInput; break;
    }
    if (result.verdict != Verdict::Agrees) result.detail = std::string(dj::word(j.verdict)) + ": " + j.detail;
    return result;
}

Result c_to_csharp(const stdfs::path& input, const stdfs::path& out, const stdfs::path& work, const translation_score::Environment& environment) {
    const auto sdk = dotnet::Sdk::find();
    if (!sdk || !sdk->available()) throw Error("translating C to C# needs the .NET SDK (dotnet.exe with Roslyn and the targeting pack)");
    const translation_score::Observer& watch = environment.observer;
    const auto translating = [&watch](std::uint64_t done, std::uint64_t total, std::string_view what) {
        if (watch.translating) watch.translating(done, total, what);
    };
    const auto checking = [&watch](std::uint64_t done, std::uint64_t total, std::string_view what) {
        if (watch.checking) watch.checking(done, total, what);
    };
    const judge_c_java::ProductionHost made = judge_c_java::make_host({environment.config});
    const jnj::Host& host = made.host;
    const std::string name = fs::to_text(input.stem());
    const stdfs::path judged = work / "judge";
    fs::make_dirs(judged);
    Result result;
    if (host.language_of(input) != "c") {
        result.verdict = Verdict::Refused;
        result.detail = "this is C++, and only C is carried to C# (classes, templates and the library are not)";
        return result;
    }
    translating(0, 0, fs::to_text(input.filename()));
    // the original first: a program clang refuses has nothing to be compared with
    const stdfs::path exe = judged / (name + ".exe");
    const stdfs::path sources[] = {input};
    const jnj::Compiled built = jnj::build_native(host, sources, exe, "c", std::nullopt, {}, {});
    if (!built.ok) {
        result.verdict = Verdict::BadInput;
        result.detail = "front end: clang: " + jnj::first_error(built.message);
        return result;
    }
    const dj::Run original = as_run(jnj::run_program({fs::to_text(exe)}, {}, judged));

    Arena arena;
    ir::Node* unit = nullptr;
    try {
        jnj::LoweringRequest request;
        request.path = input;
        request.language = "c";
        unit = host.lower(arena, request);
    } catch (const ToolError& e) {
        result.verdict = Verdict::Refused;
        result.detail = std::string("front end: ") + e.what();
        return result;
    }
    translating(0, 1, {});
    ir::Node* units[] = {unit};
    const rules::c_csharp::Result lowered = rules::c_csharp::lower(arena, units);
    if (!lowered.declined.empty()) {
        result.verdict = Verdict::Refused;
        result.detail = "declined: " + text::join(lowered.declined, "; ");
        return result;
    }
    const cs::CSharp written = cs::write_csharp(lowered.units);
    const std::vector<stdfs::path> files = written.write(judged / "cs");
    if (!written.declined.empty()) {
        const std::vector<std::string> why = written.reasons();
        result.verdict = Verdict::Refused;
        result.detail = "declined: " + text::join(why, "; ");
        return result;
    }
    translating(1, 1, {});
    checking(0, 2, "Running the C# translation");
    const dj::Run translation = dotnet_judge::csharp(dotnet_judge::CSharpToolchain::of(*sdk), files, judged / "run-trans", {.allow_unsafe = true});
    checking(1, 2, "Comparing what both print");
    result = verdict_of(dj::compare(original, translation));
    checking(2, 2, {});
    if (result.verdict != Verdict::Agrees) return result;
    for (const stdfs::path& p : files) copy_out(p, out / p.filename(), result, out);
    result.checked = "The C program and its C# translation printed the same output and exited with the same code.";
    return result;
}

Result c_to_java(const stdfs::path& input, const stdfs::path& out, const stdfs::path& work, const translation_score::Environment& environment) {
    const auto java = java::production::find_java(config::current());
    if (!java) throw Error("translating C to Java needs a JDK (java and javac): none found");
    const translation_score::Observer& watch = environment.observer;
    if (watch.translating) watch.translating(0, 0, fs::to_text(input.filename()));
    const judge_c_java::ProductionHost made = judge_c_java::make_host({environment.config});
    const jnj::Host& host = made.host;
    const std::string name = jnj::class_name(fs::to_text(input.stem()));
    const stdfs::path judged = work / "judge";
    Result result;
    if (host.language_of(input) != "c") {
        result.verdict = Verdict::Refused;
        result.detail = "this is C++, and only C is carried to Java here (classes, templates and the library are not)";
        return result;
    }
    jnj::JudgeOptions options;
    options.name = name;
    options.language = "c";
    const stdfs::path files[] = {input};
    if (watch.checking) watch.checking(0, 1, "Running the C program and its Java translation");
    const jnj::Verdict v = jnj::judge(host, files, judged, options);
    if (watch.checking) watch.checking(1, 1, {});
    switch (v.verdict) {
        case jnj::Kind::Equivalent: result.verdict = Verdict::Agrees; break;
        case jnj::Kind::Divergent: result.verdict = Verdict::Differs; break;
        case jnj::Kind::Refused: result.verdict = Verdict::Refused; break;
        case jnj::Kind::NoCompile: result.verdict = Verdict::CompileFailed; break;
        case jnj::Kind::NoOriginal: result.verdict = Verdict::BadInput; break;
    }
    if (result.verdict != Verdict::Agrees) {
        result.detail = std::string(jnj::word(v.verdict)) + ": " + v.reason;
        return result;
    }
    // handed over: the Java, the C runtime's Java sources it builds with, and how
    fs::make_dirs(out);
    fs::write_text(out / (name + ".java"), v.java.value_or(""));
    result.files.push_back(stdfs::path(name + ".java"));
    for (const stdfs::directory_entry& e : stdfs::recursive_directory_iterator(host.runtime_sources)) {
        if (!e.is_regular_file() || e.path().extension() != ".java") continue;
        copy_out(e.path(), out / "crt" / e.path().filename(), result, out);
    }
    const stdfs::path note = out / "BUILD.txt";
    fs::write_text(note, "The Java translation of " + input.filename().string() + " (" + v.tier.value_or("faithful") + " tier).\n\nIt builds with a JDK (Java 17 or later); crt/ is the C runtime in Java.\n\n"
                         "  javac -d classes crt/*.java " + name + ".java\n  java -cp classes " + name + "\n");
    result.files.push_back(stdfs::relative(note, out));
    result.checked = "The C program and its Java translation printed the same output and exited with the same code.";
    return result;
}

// ---- Python as Java and as C ------------------------------------------------------------------------------------------------------------

namespace pk = cb::translate::frontends::python::package;
namespace pin = cb::translate::frontends::python::infer;
namespace pme = cb::translate::frontends::python::methods;

// A module's zero-argument run_* functions are what is proved, as judge-py-cpp does: CPython's answers (one line of JSON each) against the translation's.
Result python_to(const std::string& to, const stdfs::path& input, const stdfs::path& out, const stdfs::path& work, const translation_score::Environment& environment) {
    const auto java = java::production::find_java(config::current());
    if (to == "java" && !java) throw Error("translating Python to Java needs a JDK (java and javac): none found");
    const translation_score::Observer& watch = environment.observer;
    if (watch.translating) watch.translating(0, 0, fs::to_text(input.filename()));
    const std::string name = fs::to_text(input.stem());
    const stdfs::path judged = work / "judge";
    fs::make_dirs(judged);
    Result result;

    // the front end: every run_* function must lower
    const std::string source_text = fs::read_text(input);
    auto program = pk::program_of_sources({{name, source_text}});
    pin::Inference inference(pme::library());
    program->solve(inference);
    pk::Options options;
    options.modules = std::set<std::string>{name};
    pk::Translation done = pk::translate(*program, options);
    const auto* module = done.find(name);
    if (module == nullptr) {
        result.verdict = Verdict::BadInput;
        result.detail = "front end: the module was not translated";
        return result;
    }
    std::vector<std::string> why;
    for (const auto& [qname, refusal] : module->refused)
        if (qname.starts_with(name + ".run_")) why.push_back(qname + ": " + refusal.reason());
    if (!why.empty()) {
        result.verdict = Verdict::Refused;
        result.detail = "refused by the front end: " + text::join(why, "; ");
        return result;
    }

    // the rule set python
    Arena arena;
    ir::Node* units[] = {module->unit};
    const rules::python_java::Result lowered = rules::python_java::lower(arena, units);
    if (!lowered.declined.empty()) {
        result.verdict = Verdict::Refused;
        result.detail = "declined: " + text::join(lowered.declined, "; ");
        return result;
    }
    if (lowered.runs.empty()) {
        result.verdict = Verdict::BadInput;
        result.detail = "this module has no run_* function. CodeBreaker proves a Python translation by running the module's zero-argument run_* functions in CPython and in the "
                        "translation, and comparing their answers; with none there is nothing to compare";
        return result;
    }

    // the translation, built and run
    dj::Run translation;
    std::vector<backends::java_l2::File> java_files;
    backends::c_java::Built c_built;
    if (to == "java") {
        try {
            java_files = backends::java_l2::files(lowered.units);
        } catch (const backends::java_l2::Decline& d) {
            result.verdict = Verdict::Refused;
            result.detail = std::string("declined: ") + d.what();
            return result;
        }
        const stdfs::path src = judged / "java" / "src";
        fs::make_dirs(src);
        for (const backends::java_l2::File& f : java_files) fs::write_text(src / fs::from_text(f.path), f.text);
        const stdfs::path javac = java->parent_path() / (java->extension() == ".exe" ? "javac.exe" : "javac");
        translation = java_judge::java(java_judge::Jdk{javac, *java}, src, "PyRun", judged / "java" / "run");
    } else {
        c_built = backends::c_java::build(arena, lowered.units, judged / "c");
        if (!c_built.exe) {
            result.verdict = c_built.why.starts_with("Decline:") ? Verdict::Refused : Verdict::CompileFailed;
            result.detail = c_built.why;
            return result;
        }
        process::ProcessSpec native;
        native.argv = {fs::to_text(*c_built.exe)};
        native.env["JRT_MAIN"] = "PyRun";
        translation = run_native(std::move(native));
    }
    if (!translation.ok) {
        result.verdict = Verdict::CompileFailed;
        result.detail = dj::first_errors(translation.log);
        return result;
    }

    // the original: CPython runs the same functions
    if (watch.checking) watch.checking(0, 2, "Running the Python module");
    const stdfs::path module_dir = judged / "py";
    fs::make_dirs(module_dir);
    fs::write_text(module_dir / (name + ".py"), source_text);
    std::string driver = "import json, sys\nsys.path.insert(0, sys.argv[1])\nimport " + name + " as m\n"
                         "def attempt(f):\n    try:\n        return f()\n    except Exception as e:\n        return {'error': type(e).__name__}\n";
    for (const std::string& r : lowered.runs) driver += "print(json.dumps(attempt(m." + r + ")))\n";
    fs::write_text(module_dir / "driver.py", driver);
    process::ProcessSpec py;
    py.argv = {tools::python_command(), "-I", "-X", "utf8", fs::to_text(module_dir / "driver.py"), fs::to_text(module_dir)};
    py.timeout = std::chrono::minutes(2);
    const process::ProcessResult original = process::run(py);
    if (original.exit_code != 0) {
        result.verdict = Verdict::BadInput;
        result.detail = "original: python failed: " + std::string(as_text(original.err)).substr(0, 400);
        return result;
    }
    if (watch.checking) watch.checking(1, 2, "Comparing the answers");
    const auto lines = [](const std::string& text_in) {
        std::vector<std::string> v;
        for (const std::string_view l : text::lines(text_in))
            if (!text::trim(l).empty()) v.emplace_back(text::trim(l));
        return v;
    };
    const std::vector<std::string> want = lines(std::string(as_text(original.out))), got = lines(translation.out);
    if (want.size() != lowered.runs.size() || got.size() != lowered.runs.size()) {
        result.verdict = Verdict::Differs;
        result.detail = std::format("{} answers expected, python gave {}, the translation gave {} (exit {})", lowered.runs.size(), want.size(), got.size(),
                                    translation.exit ? std::to_string(*translation.exit) : std::string("none"));
        return result;
    }
    for (std::size_t i = 0; i < want.size(); ++i) {
        Json a, b;
        if (!json::try_parse(want[i], a) || !json::try_parse(got[i], b) || a != b) {
            result.verdict = Verdict::Differs;
            result.detail = lowered.runs[i] + ": CPython gave " + want[i].substr(0, 120) + ", the translation gave " + got[i].substr(0, 120);
            return result;
        }
    }
    result.verdict = Verdict::Agrees;
    if (to == "java") {
        for (const backends::java_l2::File& f : java_files) copy_out(judged / "java" / "src" / fs::from_text(f.path), out / fs::from_text(f.path), result, out);
    } else {
        for (const stdfs::path& file : backends::c_java::install(c_built, name, out)) result.files.push_back(file);
    }
    result.checked = std::format("CPython and the {} translation gave the same answer for every run_* function of the module.", to == "java" ? "Java" : "C");
    return result;
}

}  // namespace

bool can_run_managed(const capability::Path& path) {
    return (path.from == "csharp" && (path.to == "java" || path.to == "c" || path.to == "go" || path.to == "rust")) || (path.from == "c" && (path.to == "csharp" || path.to == "java")) ||
           (path.from == "python" && (path.to == "java" || path.to == "c"));
}

Result run_managed(const capability::Path& path, const stdfs::path& input, const stdfs::path& out, const stdfs::path& work,
                   const translation_score::Environment& environment) {
    const stdfs::path absolute_input = stdfs::absolute(input);
    const stdfs::path absolute_work = stdfs::absolute(work);
    fs::make_dirs(absolute_work);
    fs::make_dirs(out);
    Result result = path.from == "python" ? python_to(path.to, absolute_input, out, absolute_work, environment) : path.from == "c" ? (path.to == "java" ? c_to_java(absolute_input, out, absolute_work, environment) : c_to_csharp(absolute_input, out, absolute_work, environment)) : csharp_to(path.to, absolute_input, out, absolute_work, environment);
    if (result.verdict != Verdict::Agrees) result.files.clear();
    return result;
}

}  // namespace cb::translate::translate_file
