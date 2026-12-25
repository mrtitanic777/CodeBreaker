#include "translate/dotnet/judge.hpp"

namespace cb::translate::dotnet::judge {

namespace stdfs = std::filesystem;

CSharpToolchain CSharpToolchain::of(const Sdk& sdk) {
    return {[&sdk](const CompileOptions& o) { return sdk.compile(o); },
            [&sdk](const stdfs::path& dll, const RunOptions& o) { return sdk.run(dll, o); }};
}

Run csharp(const CSharpToolchain& tools, const std::vector<stdfs::path>& files, const stdfs::path& work,
           const CSharpOptions& options) {
    program_judge::fresh_folder(work);
    const stdfs::path dll = work / (options.name + ".dll");
    const stdfs::path tmp = work / "tmp";
    const Compiled compiled = tools.compile({.sources = files, .out_dll = dll, .allow_unsafe = options.allow_unsafe, .tmp = tmp, .main = options.main});
    if (!compiled.ok) return {.log = program_judge::first_errors(compiled.log)};
    const RunResult ran = tools.run(dll, {.args = options.args, .timeout = options.timeout, .tmp = tmp});
    if (!ran.exit_code) return {.ok = true, .exit = std::nullopt, .out = "", .err = "timeout", .log = compiled.log};
    return {.ok = true, .exit = ran.exit_code, .out = ran.out, .err = ran.err, .log = compiled.log};
}

}  // namespace cb::translate::dotnet::judge
