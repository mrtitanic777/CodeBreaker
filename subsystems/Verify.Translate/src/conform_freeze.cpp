// translate/conform_freeze.cpp -- the corpus is made once from source programs and then frozen: the source's own front end writes the L2, the original
// program runs for the reference output, and both are kept beside the source. Nothing in a run reads the source again.
#include <format>

#include <nlohmann/json.hpp>

#include "core/arena.hpp"
#include "base/shipped.hpp"
#include "core/error.hpp"
#include "core/fs.hpp"
#include "core/json.hpp"
#include "core/process.hpp"
#include "core/text.hpp"
#include "core/tools.hpp"
#include "translate/dotnet/judge.hpp"
#include "translate/java_judge.hpp"
#include "translate/program_judge.hpp"
#include "translate/frontends/java/frontend.hpp"
#include "java/production.hpp"
#include "conform/conform_internal.hpp"
#include "translate/dotnet/package.hpp"
#include "translate/frontends/csharp/frontend.hpp"
#include "translate/frontends/python/methods.hpp"
#include "translate/frontends/python/package.hpp"
#include "translate/judge_native_jvm.hpp"
#include "l2/l2.hpp"
#include "translate/capability.hpp"

namespace cb::translate::conform {

namespace stdfs = std::filesystem;
namespace dj = cb::translate::program_judge;
namespace dotnet_judge = cb::translate::dotnet::judge;
namespace java_judge = cb::translate::java_judge;
namespace pk = cb::translate::frontends::python::package;
namespace in = cb::translate::frontends::python::infer;
namespace me = cb::translate::frontends::python::methods;

namespace {

struct Frozen {
    std::vector<ir::Node*> units;
    dj::Run original;
    std::string note;   // what the front end left unread, when it did
    std::vector<Json> docs;   // the L2 already made (a front end whose units do not outlive it)
};

stdfs::path cfz_javac(const stdfs::path& java) { return java.parent_path() / (java.extension() == ".exe" ? "javac.exe" : "javac"); }

Frozen cfz_java(Shared& shared, Arena& arena, const Case& c, const stdfs::path& work) {
    const auto java = java::production::find_java(config::current());
    if (!java) throw Error("freezing a Java program needs a JDK: none found");
    const stdfs::path javac = cfz_javac(*java);
    const stdfs::path src = work / "src";
    fs::make_dirs(src);
    fs::write_file(src / (c.name + ".java"), fs::read_file(c.source));
    const stdfs::path checkout = shared.environment.config.checkout_root();
    const java::frontend::DumpTools tools{*java, javac, shipped::on_disk(checkout / "config" / "translate" / "frontends" / "java" / "TreeDump.java"),
                                          shared.environment.config.state(), {}, shipped::on_disk(checkout / "config" / "translate" / "frontends" / "java" / "library")};
    Frozen f;
    f.units = java::frontend::lower_program(arena, src, tools);
    f.original = java_judge::java(java_judge::Jdk{javac, *java}, src, c.main, work / "run");
    return f;
}

Frozen cfz_csharp(Shared& shared, Arena& arena, const Case& c, const stdfs::path& work) {
    const auto sdk = dotnet::Sdk::find();
    if (!sdk || !sdk->available()) throw Error("freezing a C# program needs the .NET SDK");
    const stdfs::path checkout = shared.environment.config.checkout_root();
    const frontends::csharp::Frontend frontend(*sdk, shipped::on_disk(checkout / "config" / "translate" / "frontends" / "csharp" / "CsTreeDump.cs"), shared.environment.config.state());
    const frontends::csharp::Program program = frontend.lower(arena, {c.source}, work / "front");
    Frozen f;
    f.units = program.units;
    std::vector<std::string> refused;
    for (const auto& r : program.refused) refused.push_back(std::format("{} {}: {}", r.where, r.kind, r.why));
    if (!refused.empty()) f.note = "the front end left unread: " + text::join(refused, "; ");
    f.original = dotnet_judge::csharp(dotnet_judge::CSharpToolchain::of(*sdk), {c.source}, work / "run");
    return f;
}

Frozen cfz_c(Shared& shared, Arena& arena, const Case& c, const stdfs::path& work) {
    namespace jnj = judge_native_jvm;
    const jnj::Host& host = shared.c_java_host().host;
    jnj::LoweringRequest request;
    request.path = stdfs::absolute(c.source);
    request.language = "c";
    Frozen f;
    ir::Node* unit = host.lower(arena, request);
    if (auto* u = ir::get<ir::Unit>(unit)) u->path = fs::to_text(c.source.filename());   // (the file's name, not where this machine keeps it)
    f.units.push_back(unit);
    fs::make_dirs(work);
    const stdfs::path exe = work / (c.name + ".exe");
    const jnj::Compiled built = jnj::build_native(host, std::vector<stdfs::path>{stdfs::absolute(c.source)}, exe, "c", std::nullopt, {}, {});
    if (!built.ok) {
        f.original.log = "clang: " + built.message;
        return f;
    }
    process::ProcessSpec spec;
    spec.argv = {fs::to_text(exe)};
    spec.timeout = std::chrono::seconds(60);
    const process::ProcessResult r = process::run(spec);
    f.original.ok = true;
    f.original.exit = r.timed_out ? std::nullopt : std::optional<std::uint32_t>(r.exit_code);
    f.original.out = std::string(as_text(r.out));
    f.original.err = std::string(as_text(r.err));
    return f;
}

// A Python module: its run_* functions are what is judged, each answering one JSON value; CPython's answers are the reference.
Frozen cfz_python(Shared&, Arena&, const Case& c, const stdfs::path& work) {
    const std::string source_text = fs::read_text(c.source);
    auto program = pk::program_of_sources({{c.name, source_text}});
    in::Inference inference(me::library());
    program->solve(inference);
    pk::Options options;
    options.modules = std::set<std::string>{c.name};
    pk::Translation done = pk::translate(*program, options);
    const auto* module = done.find(c.name);
    if (module == nullptr) throw Error(c.id + ": the Python front end did not translate the module");
    Frozen f;
    f.docs.push_back(l2::to_json(*module->unit));
    std::vector<std::string> left;
    for (const auto& [qname, refusal] : module->refused)
        if (qname.starts_with(c.name + ".run_")) left.push_back(qname + ": " + refusal.reason());
    if (!left.empty()) f.note = "the front end refused: " + text::join(left, "; ");
    const std::vector<std::string> runs = python_runs(*module->unit);
    if (runs.empty()) throw Error(c.id + ": no run_* function was translated");
    fs::make_dirs(work / "py");
    fs::write_text(work / "py" / (c.name + ".py"), source_text);
    std::string driver = "import json, sys\nsys.path.insert(0, sys.argv[1])\nimport " + c.name + " as m\n"
                         "def attempt(f):\n    try:\n        return f()\n    except Exception as e:\n        return {'error': type(e).__name__}\n";
    for (const std::string& r : runs) driver += "print(json.dumps(attempt(m." + r + ")))\n";
    fs::write_text(work / "py" / "driver.py", driver);
    process::ProcessSpec py;
    py.argv = {tools::python_command(), "-I", "-X", "utf8", fs::to_text(work / "py" / "driver.py"), fs::to_text(work / "py")};
    py.timeout = std::chrono::minutes(2);
    const process::ProcessResult r = process::run(py);
    f.original.ok = true;
    f.original.exit = r.timed_out ? std::nullopt : std::optional<std::uint32_t>(r.exit_code);
    f.original.out = std::string(as_text(r.out));
    f.original.err = std::string(as_text(r.err));
    return f;
}

}  // namespace

std::string freeze(const Environment& environment, const Corpus&, const Case& c) {
    Shared shared(environment);
    const stdfs::path work = environment.config.checkout_root() / "work" / "conform-freeze" / c.id;
    fs::remove_tree(work);
    fs::make_dirs(work);
    Arena arena;
    Frozen f;
    if (c.lang == "java") f = cfz_java(shared, arena, c, work);
    else if (c.lang == "csharp") f = cfz_csharp(shared, arena, c, work);
    else if (c.lang == "c") f = cfz_c(shared, arena, c, work);
    else if (c.lang == "python") f = cfz_python(shared, arena, c, work);
    else throw Error("no front end is wired to freeze " + c.lang + " programs (" + c.id + ")");

    if (!f.original.ok || !f.original.exit || *f.original.exit != 0) {
        const std::string why = !f.original.log.empty() ? f.original.log : f.original.err;
        throw Error(std::format("{}: the original program does not run clean (exit {}): {}", c.id, f.original.exit ? std::to_string(*f.original.exit) : std::string("timeout"),
                                why.substr(0, 800)));
    }
    Json docs = Json::array();
    for (Json d : f.docs) {
        d["lang"] = c.lang;
        docs.push_back(std::move(d));
    }
    for (ir::Node* unit : f.units) {
        if (auto* u = ir::get<ir::Unit>(unit)) u->lang = c.lang;
        docs.push_back(l2::to_json(*unit));
    }
    fs::write_text(c.l2, json::dump(docs, json::Style::Compact));
    const std::string reference = dj::normalise(f.original.out) + "\n";
    fs::write_text(c.expected, reference);
    fs::remove_tree(work);
    const std::size_t lines = static_cast<std::size_t>(std::count(reference.begin(), reference.end(), '\n'));
    return std::format("{} units, {} lines of output{}", f.units.size() + f.docs.size(), lines, f.note.empty() ? std::string() : "; " + f.note);
}

}  // namespace cb::translate::conform
