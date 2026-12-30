#include "translate/judge_cs_cpp_command.hpp"

#include <algorithm>
#include <format>

#include "base/shipped.hpp"
#include "core/arena.hpp"
#include "core/error.hpp"
#include "core/fs.hpp"
#include "core/json.hpp"
#include "core/log.hpp"
#include "core/process.hpp"
#include "core/text.hpp"
#include "translate/backends/csharp_cpp17.hpp"
#include "translate/dotnet/judge.hpp"
#include "translate/frontends/csharp/frontend.hpp"
#include "l2/l2.hpp"

namespace cb::translate::judge_cs_cpp {

namespace stdfs = std::filesystem;
namespace dj = cb::translate::program_judge;
namespace dotnet_judge = cb::translate::dotnet::judge;
namespace ir = cb::translate::ir;

Score judge_program(const dotnet::Sdk& sdk, const Environment& environment, const Cxx& cxx, const std::string& name, const std::vector<stdfs::path>& files,
                    const stdfs::path& work, bool write_l2) {
    Score score{.program = name};
    dj::fresh_folder(work);   // (a compiler runs in the folder of the source, so every path given is made absolute)
    const stdfs::path checkout = environment.config.checkout_root();
    const frontends::csharp::Frontend frontend(sdk, shipped::on_disk(checkout / "config" / "translate" / "frontends" / "csharp" / "CsTreeDump.cs"), environment.config.state());

    const Observer& watch = environment.observer;
    const auto translating = [&watch](std::uint64_t done, std::uint64_t total, std::string_view what) {
        if (watch.translating) watch.translating(done, total, what);
    };
    const auto checking = [&watch](std::uint64_t done, std::uint64_t total, std::string_view what) {
        if (watch.checking) watch.checking(done, total, what);
    };
    translating(0, 0, files.empty() ? std::string("the program") : fs::to_text(files.front().filename()));
    Arena arena;
    frontends::csharp::Program program;
    try {
        program = frontend.lower(arena, files, work);
    } catch (const Error& e) {
        score.lowers = false;
        score.detail = std::string("front end: ") + e.what();
        return score;
    }
    if (write_l2) {
        Json docs = Json::array();
        for (ir::Node* u : program.units) docs.push_back(l2::to_json(*u));
        fs::write_text(work / "program.l2.json", docs.dump(1));
    }
    score.lowers = program.refused.empty();
    if (!program.refused.empty()) {
        std::vector<std::string> why;
        for (const auto& r : program.refused) why.push_back(std::format("{} {}: {}", r.where, r.kind, r.why));
        score.detail = "refused by the front end: " + text::join(why, "; ");
        return score;
    }

    std::uint64_t functions = 0;   // what there is to write: every method the front end lowered
    for (ir::Node* u : program.units)
        for (ir::Node* n : ir::walk(u))
            if (ir::get<ir::MethodDecl>(n) != nullptr) ++functions;
    translating(0, functions, {});
    const backends::csharp_cpp17::Output out = backends::csharp_cpp17::write(program.units);
    score.writes = out.declined.empty();
    if (!out.declined.empty()) {
        std::vector<std::string> why;
        for (const auto& g : out.declined) why.push_back(g.text());
        score.detail = "declined: " + text::join(why, "; ");
        return score;
    }
    translating(functions, functions, {});
    const stdfs::path cpp_dir = work / "cpp";
    fs::make_dirs(cpp_dir);
    const stdfs::path source = cpp_dir / (name + ".cpp");
    const stdfs::path exe = cpp_dir / (name + ".exe");
    fs::write_text(source, out.source);
    std::string log;
    checking(0, 4, "Building the C++ translation");
    score.compiles = host_cxx::build_program(cxx, shipped::on_disk(checkout / "config" / "translate" / "runtime" / "cpp17"), source, exe, log);
    if (!*score.compiles) {
        score.detail = "compile: " + dj::first_errors(log);
        return score;
    }

    checking(1, 4, "Running the C# program");
    const dotnet_judge::CSharpToolchain tools = dotnet_judge::CSharpToolchain::of(sdk);
    const dj::Run original = dotnet_judge::csharp(tools, files, work / "run-orig");
    checking(2, 4, "Running the translation");
    dj::Run translation;
    translation.ok = true;
    {
        process::ProcessSpec run;
        run.argv = {fs::to_text(exe)};
        run.timeout = std::chrono::duration_cast<std::chrono::milliseconds>(dj::kTimeout);
        const process::ProcessResult r = process::run(run);
        translation.exit = r.timed_out ? std::nullopt : std::optional<std::uint32_t>(r.exit_code);
        translation.out = std::string(as_text(r.out));
        translation.err = std::string(as_text(r.err));
    }
    fs::write_text(work / "original.out.txt", original.out);
    fs::write_text(work / "translated.out.txt", translation.out);
    checking(3, 4, "Comparing what both print");
    const dj::Judgement j = dj::compare(original, translation);
    checking(4, 4, {});
    score.agrees = j.verdict == dj::Verdict::Equivalent;
    if (!*score.agrees) score.detail = std::string(dj::word(j.verdict)) + ": " + j.detail;
    return score;
}

namespace {

struct Program {
    std::string name;
    std::vector<stdfs::path> files;
};

std::vector<Program> programs_of(const std::vector<std::string>& given, const stdfs::path& corpus) {
    std::vector<Program> out;
    if (given.empty()) {
        for (const stdfs::path& f : frontends::csharp::sources(corpus)) out.push_back({fs::to_text(f.stem()), {f}});
        return out;
    }
    for (const std::string& g : given) {
        const stdfs::path p = fs::from_text(g);
        if (std::error_code ec; !stdfs::exists(p, ec)) throw UsageError("no file or folder '" + g + "'");
        std::vector<stdfs::path> files = frontends::csharp::sources(stdfs::absolute(p));
        if (files.empty()) throw UsageError("no C# source in '" + g + "'");
        out.push_back({fs::to_text(p.stem()), std::move(files)});
    }
    return out;
}

int run_judge(const cli::Args& args, const Environment& environment) {
    const auto sdk = dotnet::Sdk::find();
    if (!sdk || !sdk->available()) throw ToolError("dotnet", 0, "", "judge-cs-cpp needs the .NET SDK (dotnet.exe with Roslyn and the targeting pack)");
    const auto cxx = host_cxx::find_cxx(args.value_or("cxx", ""));
    if (!cxx) throw ToolError("c++", 0, "", "judge-cs-cpp needs a C++17 compiler (g++, clang++ or Visual Studio's cl): none found");
    const stdfs::path work = stdfs::absolute(args.value("work") ? fs::from_text(*args.value("work")) : environment.config.state() / "translate" / "judge-cs-cpp");
    const std::vector<Program> programs = programs_of(args.values("files"), environment.config.checkout_root() / "tools" / "tests" / "translate" / "corpus" / "csharp");
    std::vector<Score> scores;
    for (const Program& p : programs) scores.push_back(judge_program(*sdk, environment, *cxx, p.name, p.files, work / p.name, args.flag("l2")));
    cb::out("{}", translation_score::table(scores));
    const auto agreeing = std::count_if(scores.begin(), scores.end(), [](const Score& s) { return s.agrees.value_or(false); });
    cb::out("{} of {} programs agree\n", agreeing, scores.size());
    if (!args.flag("keep")) {
        std::error_code ec;
        stdfs::remove_all(work, ec);
    }
    return static_cast<std::size_t>(agreeing) == scores.size() ? 0 : 1;
}

}  // namespace

cli::Command command(const Environment& environment) {
    cli::Command c;
    c.name = "judge-cs-cpp";
    c.summary = "C# -> C++17 judged: lowered, written, compiled, run beside the C# program";
    c.area = "Translate";
    c.params = {cli::Positional{.name = "files", .help = "C# files or folders, each one program (default: the C# corpus)", .required = false, .variadic = true},
                cli::Option{.name = "cxx", .help = "the C++ compiler: gcc, clang, msvc or a path (default: the first of those found)", .arg = cli::Arg::Value, .value_name = "COMPILER"},
                cli::Option{.name = "work", .help = "the working folder", .arg = cli::Arg::Value, .value_name = "DIR"},
                cli::Option{.name = "l2", .help = "write each program's IR (program.l2.json) into its working folder"},
                cli::Option{.name = "keep", .help = "keep the working folder"}};
    c.handler = [environment](const cli::Args& args) { return run_judge(args, environment); };
    return c;
}

int main(const std::vector<std::string>& args, const Environment& environment) {
    cli::Cli cli("codebreaker", {command(environment)});
    std::vector<std::string> full = {"judge-cs-cpp"};
    full.insert(full.end(), args.begin(), args.end());
    return cli.run(full);
}

}  // namespace cb::translate::judge_cs_cpp
