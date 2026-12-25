// cb-unity: alone
// translate/backends/fsharp_build.cpp -- see fsharp_build.hpp.
#include "translate/backends/fsharp_build.hpp"

#include <algorithm>

#include "core/fs.hpp"
#include "core/process.hpp"
#include "core/text.hpp"
#include "translate/program_judge.hpp"

namespace cb::translate::backends::fsharp_l2 {

namespace stdfs = std::filesystem;

namespace {
stdfs::path fsharp_dir(const dotnet::Sdk& sdk) { return *sdk.sdk_dir() / "FSharp"; }
}  // namespace

bool available(const dotnet::Sdk& sdk) {
    return sdk.available() && sdk.sdk_dir() && stdfs::is_regular_file(fsharp_dir(sdk) / "fsc.dll") && stdfs::is_regular_file(fsharp_dir(sdk) / "FSharp.Core.dll");
}

std::optional<std::string> build(const dotnet::Sdk& sdk, const stdfs::path& source, const stdfs::path& folder) {
    fs::make_dirs(folder);
    const stdfs::path dll = folder / "Program.dll";
    process::ProcessSpec spec;
    spec.argv = {fs::to_text(sdk.exe()), fs::to_text(fsharp_dir(sdk) / "fsc.dll"), "--nologo", "--noframework", "--targetprofile:netcore", "--target:exe", "--debug-",
                 "--nowarn:3370,64,25,26,49,760,1182,3391", "-o:" + fs::to_text(dll), "-r:" + fs::to_text(fsharp_dir(sdk) / "FSharp.Core.dll")};
    std::vector<std::string> refs;
    for (const auto& e : stdfs::directory_iterator(*sdk.reference_dir()))
        if (e.path().extension() == ".dll") refs.push_back("-r:" + fs::to_text(e.path()));
    std::ranges::sort(refs);
    spec.argv.insert(spec.argv.end(), refs.begin(), refs.end());
    spec.argv.push_back(fs::to_text(source));
    spec.err = process::Capture::Merge;
    spec.timeout = std::chrono::seconds(300);
    const process::ProcessResult built = process::run(spec);
    if (built.exit_code != 0 || !stdfs::exists(dll)) return translate::program_judge::first_errors(std::string(as_text(built.out)));
    fs::write_file(folder / "FSharp.Core.dll", fs::read_file(fsharp_dir(sdk) / "FSharp.Core.dll"));
    sdk.write_runtimeconfig(dll);
    return std::nullopt;
}

}  // namespace cb::translate::backends::fsharp_l2
