// Tests of dotnet/decompiler's C# stage on the .NET Framework 4.x assemblies that Windows keeps (mscorlib, System, System.Core, System.Xml:
// %WINDIR%\Microsoft.NET\Framework64\v4.0.30319). They are found where they are: no copy is kept in the repository, and a machine without
// them (Linux, another Windows) skips the tests with that reason.
//
//  - (opt-in: CB_DOTNET_FRAMEWORK_ALL=1, about 2 minutes) every top-level type of each assembly decompiles, one by one, without an exception and
//    without a body the decompiler recorded as failed (errors()), within a time limit;
//  - a few small types decompile to what ilspycmd 11.0 writes for them (testdata/golden/framework/manifest.txt: the SHA-256 and length of its text,
//    and the SHA-256 of the very assembly each was recorded from; another build of the framework skips this comparison with that reason). No
//    Microsoft code is kept in the repository. A difference writes the port's text, and ilspycmd's when it is installed, to a folder it names.
#include <algorithm>
#include <chrono>
#include <filesystem>
#include <format>
#include <sstream>
#include <string>
#include <vector>

#include "core/crypto.hpp"
#include "core/env.hpp"
#include "core/fs.hpp"
#include "core/process.hpp"
#include "core/testing.hpp"
#include "dotnet/decompiler/csharp/csharp_decompiler.hpp"
#include "dotnet/decompiler/decompiler_settings.hpp"
#include "dotnet/decompiler/metadata/universal_assembly_resolver.hpp"
#include "dotnet/decompiler/typesystem/metadata_module.hpp"

namespace cb::dotnet::decompiler::csharp {
namespace framework_test {

// The settings of the command line tool when no option is given (what the golden text was written with).
DecompilerSettings cmd_settings() {
    DecompilerSettings settings(LanguageVersion::Latest);
    settings.throw_on_assembly_resolve_errors = false;
    settings.remove_dead_code = false;
    settings.remove_dead_stores = false;
    settings.use_nested_directories_for_namespaces = false;
    return settings;
}

// The Framework folder, or Skipped with the reason.
std::filesystem::path framework_folder() {
    const std::optional<std::string> windir = env::get("WINDIR");
    std::error_code ec;
    const std::filesystem::path dir = std::filesystem::path(windir.value_or("")) / "Microsoft.NET" / "Framework64" / "v4.0.30319";
    if (!windir || !std::filesystem::is_directory(dir, ec)) throw cb::testing::Skipped("needs the .NET Framework 4.x assemblies (%WINDIR%\\Microsoft.NET\\Framework64\\v4.0.30319)");
    return dir;
}

std::filesystem::path framework_assembly(const std::string& name) {
    const std::filesystem::path file = framework_folder() / name;
    std::error_code ec;
    if (!std::filesystem::is_regular_file(file, ec)) throw cb::testing::Skipped("needs " + file.string());
    return file;
}

std::string lf(std::string text) {
    text.erase(std::remove(text.begin(), text.end(), '\r'), text.end());
    return text;
}

}  // namespace framework_test

// The seconds each assembly gets for all its types (the largest, mscorlib, takes about 40 s here).
constexpr double kSecondsPerAssembly = 300;

// Every top-level type of an assembly decompiles, one at a time as `ilspycmd -t` does: no exception, no body that failed, in time.
CB_TEST("dotnet.decompiler.csharp.framework_assemblies_decompile_every_type", [] {
    using namespace framework_test;
    (void)cb::testing::opt_in("CB_DOTNET_FRAMEWORK_ALL", "1 (decompiles every type of four Framework assemblies: about 2 minutes)");
    std::size_t assemblies = 0;
    std::string skipped;
    for (const char* name : {"System.Xml.dll", "System.Core.dll", "System.dll", "mscorlib.dll"}) {
        std::filesystem::path file;
        try {
            file = framework_assembly(name);
        } catch (const cb::testing::Skipped& s) {
            skipped = s.what();
            continue;
        }
        const std::shared_ptr<metadata::PEFile> module = metadata::PEFile::open(file);
        metadata::UniversalAssemblyResolver resolver(file, false, metadata::detect_target_framework_id(*module));
        DecompilerSettings settings = cmd_settings();
        CSharpDecompiler decompiler(file, resolver, settings);
        std::vector<typesystem::FullTypeName> types;
        for (const typesystem::ITypeDefinition* type : decompiler.type_system().main_metadata_module().top_level_type_definitions())
            types.push_back(type->full_type_name());
        CB_CHECK(types.size() > 100);

        const auto start = std::chrono::steady_clock::now();
        std::size_t lines = 0;
        std::vector<std::string> failures;
        for (const typesystem::FullTypeName& type : types) {
            const std::string type_name = type.reflection_name();
            try {
                const std::string text = decompiler.decompile_type_as_string(type);
                lines += static_cast<std::size_t>(std::count(text.begin(), text.end(), '\n'));
                for (const DecompilerError& error : decompiler.errors())
                    failures.push_back(type_name + ": " + CSharpDecompiler::get_error_headline(error));
            } catch (const std::exception& e) {
                failures.push_back(type_name + ": threw " + e.what());
            }
        }
        const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();

        std::string report;
        for (std::size_t i = 0; i < std::min<std::size_t>(failures.size(), 12); ++i) report += "\n  " + failures[i];
        CB_CHECK_EQ(std::format("{}: {} of {} types failed{}", name, failures.size(), types.size(), report),
                    std::format("{}: 0 of {} types failed", name, types.size()));
        CB_CHECK(lines > types.size());   // (not empty text for each)
        CB_CHECK_EQ(std::format("{} took {}", name, seconds < kSecondsPerAssembly ? "its time" : std::format("{:.0f} s", seconds)),
                    std::format("{} took its time", name));
        std::fprintf(stderr, "  %s: %zu types, %zu lines, %.1f s\n", name, types.size(), lines, seconds);
        ++assemblies;
    }
    if (assemblies == 0) throw cb::testing::Skipped(skipped.empty() ? "needs the .NET Framework 4.x assemblies" : skipped);
});

// A few small types against the hash of what ilspycmd 11.0 wrote for them, when this machine's assembly is the one it was recorded from.
CB_TEST("dotnet.decompiler.csharp.framework_types_match_ilspycmd", [] {
    using namespace framework_test;
    const std::filesystem::path golden = cb::testing::data_path("dotnet/testdata/golden/framework");
    std::istringstream manifest(fs::read_text(golden / "manifest.txt"));
    std::vector<std::pair<std::string, std::string>> hashes;
    struct Type { std::string assembly, name, sha256; std::size_t length = 0; };
    std::vector<Type> types;
    for (std::string line; std::getline(manifest, line);) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty() || line[0] == '#') continue;
        std::istringstream fields(line);
        std::string kind;
        fields >> kind;
        if (kind == "assembly") {
            std::string name, hash;
            fields >> name >> hash;
            hashes.emplace_back(name, hash);
        } else if (kind == "type") {
            Type t;
            fields >> t.assembly >> t.name >> t.sha256 >> t.length;
            types.push_back(t);
        }
    }
    CB_CHECK_EQ(hashes.size(), std::size_t{3});
    CB_CHECK_EQ(types.size(), std::size_t{5});

    std::size_t compared = 0;
    std::string skipped;
    for (const auto& [assembly, hash] : hashes) {
        std::filesystem::path file;
        try {
            file = framework_assembly(assembly);
        } catch (const cb::testing::Skipped& s) {
            skipped = s.what();
            continue;
        }
        if (cb::crypto::to_hex(cb::crypto::sha256(fs::read_file(file))) != hash) {
            skipped = assembly + " is another build of the framework than the golden text was recorded from";
            continue;
        }
        const std::shared_ptr<metadata::PEFile> module = metadata::PEFile::open(file);
        metadata::UniversalAssemblyResolver resolver(file, false, metadata::detect_target_framework_id(*module));
        DecompilerSettings settings = cmd_settings();
        CSharpDecompiler decompiler(file, resolver, settings);
        for (const Type& t : types) {
            if (t.assembly != assembly) continue;
            const std::string text = lf(decompiler.decompile_type_as_string(typesystem::FullTypeName(t.name)));
            CB_CHECK_EQ(std::format("{}: {} errors", t.name, decompiler.errors().size()), std::format("{}: 0 errors", t.name));
            const std::string ours = std::format("{} {} {}", t.name, cb::crypto::to_hex(cb::crypto::sha256(cb::as_bytes(text))), text.size());
            const std::string theirs = std::format("{} {} {}", t.name, t.sha256, t.length);
            std::string where;
            if (ours != theirs) {
                // a diff is one command away: the port's text and, when ilspycmd is installed, its own, in a folder that is kept
                fs::ScopedTempDir dir("cb-framework-types");
                const std::filesystem::path mine = dir.path() / (t.name + ".port.cs");
                fs::write_text(mine, text);
                where = "\n  the port's text: " + fs::to_text(mine);
                if (fs::which("ilspycmd")) {
                    const std::filesystem::path reference = dir.path() / (t.name + ".ilspycmd.cs");
                    process::ProcessSpec spec;
                    spec.argv = {"ilspycmd", "--disable-updatecheck", "-t", t.name, fs::to_text(file)};
                    spec.out = process::Capture::ToFile(reference);
                    process::run(spec);
                    where += "\n  ilspycmd's: " + fs::to_text(reference) + " (it writes CRLF line ends)";
                } else {
                    where += "\n  ilspycmd is not installed here";
                }
                dir.release();
            }
            CB_CHECK_EQ(ours + where, theirs);
            ++compared;
        }
    }
    if (compared == 0) throw cb::testing::Skipped(skipped.empty() ? "needs the .NET Framework 4.x assemblies" : skipped);
});

}  // namespace cb::dotnet::decompiler::csharp
