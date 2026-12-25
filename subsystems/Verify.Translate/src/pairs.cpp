#include "conform/pairs.hpp"

#include <algorithm>

#include "core/fs.hpp"
#include "core/process.hpp"
#include "core/text.hpp"
#include "dotnet_client/dotnet_client.hpp"
#include "java/decompiler/lower_l2.hpp"
#include "translate/dotnet/judge.hpp"
#include "translate/rules/java_csharp.hpp"

namespace cb::translate::pairs {

namespace stdfs = std::filesystem;
namespace cs = cb::dotnet_client;   // the one C# back end, in DotNet.dll

namespace {

std::vector<std::string> texts(const std::vector<Refusal>& refused) {
    std::vector<std::string> out;
    for (const Refusal& r : refused) out.push_back(r.text());
    return out;
}

Verdict judged(const std::vector<Refusal>& refused, program_judge::Run original, program_judge::Run translation, std::vector<stdfs::path> files) {
    const std::vector<std::string> shown = texts(refused);
    const program_judge::Judgement j = program_judge::compare(original, translation, shown);
    return {j.verdict, j.detail, refused, std::move(files), std::move(original), std::move(translation)};
}

void add_ledger(std::vector<Refusal>& refused, const std::vector<cs::Declined>& declined) {
    for (const cs::Declined& g : declined) refused.push_back({g.where, g.kind, g.why});
}

void add_unsupported(std::vector<Refusal>& refused, const std::vector<ir::Node*>& units) {
    for (ir::Node* unit : units) {
        for (ir::Node* n : ir::unsupported(unit)) {
            const auto* u = ir::get<ir::Unsupported>(n);
            const std::string kind = u->kind.value_or("None");
            refused.push_back({ir::get<ir::Unit>(unit)->path.value_or(""), kind, u->raw.value_or(kind)});
        }
    }
}

}  // namespace

frontends::csharp::Program Pairs::units(const std::vector<stdfs::path>& files, const stdfs::path& work) const {
    program_judge::fresh_folder(work);
    return csharp.lower(arena, files, work);
}

Verdict Pairs::csharp_to_csharp(const std::vector<stdfs::path>& files, const stdfs::path& work, const std::optional<std::string>& main) const {
    frontends::csharp::Program program = units(files, work);
    std::vector<Refusal> refused;
    for (const auto& r : program.refused) refused.push_back({r.where, r.kind, r.why});
    const cs::CSharp out = cs::write_csharp(program.units);
    const std::vector<stdfs::path> paths = out.write(work / "cs");
    add_ledger(refused, out.declined);
    const dotnet::judge::CSharpToolchain tools = dotnet::judge::CSharpToolchain::of(sdk);
    program_judge::Run original = dotnet::judge::csharp(tools, files, work / "run-orig", {.main = main});
    program_judge::Run translation = dotnet::judge::csharp(tools, paths, work / "run-trans", {.main = main});
    return judged(refused, std::move(original), std::move(translation), paths);
}

Verdict Pairs::java_to_csharp(const stdfs::path& src_dir, const std::string& main, const stdfs::path& work, const JavaSide& java) const {
    program_judge::fresh_folder(work);
    std::vector<ir::Node*> units = cb::java::frontend::lower_program(arena, src_dir, java.tools);
    for (ir::Node* u : units) ir::get<ir::Unit>(u)->lang = "java";
    cs::CSharpOptions options;
    if (java.registry != nullptr) options.restate_java = rules::java_csharp::csharp_restater(*java.registry);
    options.runtime_dir = java.runtime_dir;
    const cs::CSharp out = cs::write_csharp(units, options);
    const std::vector<stdfs::path> paths = out.write(work / "cs");
    std::vector<Refusal> refused;
    add_ledger(refused, out.declined);
    add_unsupported(refused, units);
    const dotnet::judge::CSharpToolchain tools = dotnet::judge::CSharpToolchain::of(sdk);
    program_judge::Run original = java_judge::java(java.jdk, src_dir, main, work / "run-orig");
    program_judge::Run translation = dotnet::judge::csharp(tools, paths, work / "run-trans", {.main = main});
    return judged(refused, std::move(original), std::move(translation), paths);
}

Verdict Pairs::jvm_to_csharp(const stdfs::path& src_dir, const std::string& main, const stdfs::path& work, const JavaSide& java) const {
    program_judge::fresh_folder(work);
    program_judge::Run original = java_judge::java(java.jdk, src_dir, main, work / "run-orig");
    if (!java.jdk) return judged({}, std::move(original), {}, {});
    // the bytecode the decompiler reads: javac's for Java 8, or 17
    const stdfs::path classes = work / "classes";
    fs::make_dirs(classes);
    std::vector<std::string> sources;
    std::error_code ec;
    for (stdfs::recursive_directory_iterator it(src_dir, ec), end; !ec && it != end; it.increment(ec)) {
        if (it->is_regular_file() && it->path().extension() == ".java") sources.push_back("\"" + text::replace_all(fs::to_text(it->path()), "\\", "/") + "\"");
    }
    std::ranges::sort(sources);
    fs::write_text(work / "files.txt", text::join(sources, "\n"));
    process::ProcessResult built;
    for (const char* release : {"8", "17"}) {   // (a program of a later Java's language as Java 17's, its string concatenation inline: no invokedynamic)
        process::ProcessSpec compile;
        compile.argv = {fs::to_text(java.jdk->javac), "--release", release, "-XDstringConcat=inline", "-nowarn", "-encoding", "UTF-8", "-d", fs::to_text(classes),
                        "@" + fs::to_text(work / "files.txt")};
        compile.err = process::Capture::Merge;
        built = process::run(compile);
        if (built.exit_code == 0) break;
    }
    if (built.exit_code != 0) return judged({{"javac", "compile", std::string(built.out.begin(), built.out.end())}}, std::move(original), {}, {});

    cb::java::decompiler::DecompileRequest request;
    request.sources = {classes};
    request.options = {{"rsy", "1"}};   // (the compiler's synthetic members are not the program's: Java 17's $values(), an enum body's access constructor)
    const cb::java::decompiler::lower_l2::Lowered lowered = cb::java::decompiler::lower_l2::decompile(request, arena, {.jdk = java.jdk->jvm.parent_path().parent_path()});
    cs::CSharpOptions options;
    if (java.registry != nullptr) options.restate_java = rules::java_csharp::csharp_restater(*java.registry);
    options.runtime_dir = java.runtime_dir;
    const cs::CSharp out = cs::write_csharp(lowered.units, options);
    const std::vector<stdfs::path> paths = out.write(work / "cs");
    std::vector<Refusal> refused;
    add_ledger(refused, out.declined);
    add_unsupported(refused, lowered.units);
    const dotnet::judge::CSharpToolchain tools = dotnet::judge::CSharpToolchain::of(sdk);
    program_judge::Run translation = dotnet::judge::csharp(tools, paths, work / "run-trans", {.main = main});
    return judged(refused, std::move(original), std::move(translation), paths);
}

}  // namespace cb::translate::pairs
