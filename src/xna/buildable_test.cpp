// xna/buildable_test.cpp -- a decompiled .NET project made to build: the Costura unpacking, the project fixes, and the build that proves it
// (the last on a small Costura-packed program built here from source, when the .NET SDK is on the machine).
#include "xna/buildable.hpp"

#include "core/fs.hpp"
#include "core/process.hpp"
#include "core/testing.hpp"
#include "formats/deflate.hpp"
#include "xna/run.hpp"

namespace {

namespace stdfs = std::filesystem;
using namespace cb;

// A WAV stream resource and a BinaryFormatter object, as ILSpy writes both.
constexpr const char* kResx = R"(<?xml version="1.0" encoding="utf-8"?>
<root>
  <data name="beep" mimetype="application/x-microsoft.net.object.binary.base64"><value>UklGRiQAAABXQVZF</value></data>
  <data name="arrow" mimetype="application/x-microsoft.net.object.binary.base64"><value>AAEAAAD/////AQAAAAAAAAA=</value></data>
</root>
)";

constexpr const char* kProject = R"(<Project Sdk="Microsoft.NET.Sdk.WindowsDesktop">
  <PropertyGroup>
    <TargetFramework>net9.0</TargetFramework>
  </PropertyGroup>
  <ItemGroup>
    <Reference Include="Packed" />
  </ItemGroup>
</Project>
)";

void bt_run(const std::vector<std::string>& argv, const stdfs::path& cwd) {
    const process::ProcessResult r = process::run({.argv = argv, .cwd = cwd, .err = process::Capture::Merge, .timeout = std::chrono::minutes(5)});
    if (r.exit_code != 0) throw std::runtime_error("dotnet failed: " + std::string(r.out.begin(), r.out.end()).substr(0, 2000));
}

}  // namespace

CB_TEST("xna.buildable.stream_resources_become_files_and_the_project_builds_where_it_lies", [] {
    fs::ScopedTempDir dir{"cbbuildable"};
    const stdfs::path project = dir.path() / "App";
    fs::write_text(project / "App.csproj", kProject);
    fs::write_text(project / "App.Resources.resx", kResx);
    fs::write_text(project / xna::buildable::kReferencesFolder / "Packed.dll", "stand-in");

    const xna::buildable::Changes c = xna::buildable::make_buildable(project, testing::data_path("dotnet/testdata/inputs/Sample.dll"));
    CB_CHECK(c.sdk_renamed);
    CB_CHECK_EQ(c.stream_resources, std::size_t{1});   // the WAV; the serialized object stays
    CB_CHECK_EQ(c.hint_paths, std::size_t{1});
    CB_CHECK_EQ(c.references_added, std::size_t{0});   // not a .NET Framework project

    const std::string resx = fs::read_text(project / "App.Resources.resx");
    CB_CHECK(resx.find(R"(<data name="beep" type="System.Resources.ResXFileRef, System.Windows.Forms"><value>Resources\beep.wav;System.IO.MemoryStream, mscorlib</value></data>)") != std::string::npos);
    CB_CHECK(resx.find(R"(<data name="arrow" mimetype="application/x-microsoft.net.object.binary.base64">)") != std::string::npos);
    CB_CHECK(fs::read_text(project / "Resources" / "beep.wav").starts_with("RIFF"));
    const std::string csproj = fs::read_text(project / "App.csproj");
    CB_CHECK(csproj.find(R"(<Project Sdk="Microsoft.NET.Sdk">)") != std::string::npos);
    CB_CHECK(csproj.find(R"(<Reference Include="Packed"><HintPath>references\Packed.dll</HintPath></Reference>)") != std::string::npos);

    // again: nothing more to do
    const xna::buildable::Changes again = xna::buildable::make_buildable(project, testing::data_path("dotnet/testdata/inputs/Sample.dll"));
    CB_CHECK(!again.sdk_renamed);
    CB_CHECK_EQ(again.stream_resources + again.hint_paths + again.references_added, std::size_t{0});
});

CB_TEST("xna.buildable.a_program_costura_did_not_pack_unpacks_nothing", [] {
    fs::ScopedTempDir dir{"cbbuildable"};
    CB_CHECK(xna::buildable::unpack_costura(testing::data_path("dotnet/testdata/inputs/Sample.dll"), dir.path() / "refs").empty());
    CB_CHECK(!stdfs::exists(dir.path() / "refs"));
});

// The whole way, on a program built here: a library with an `out` parameter packed by Costura's convention into the program that calls it.
// Without the library ILSpy writes the call with `ref`; unpacked and given to it, the call has `out`, and the project builds.
CB_TEST("xna.buildable.a_costura_packed_program_comes_back_as_csharp_that_builds", [] {
    const std::optional<stdfs::path> dotnet = xna::buildable::find_dotnet();
    if (!dotnet) throw testing::Skipped("needs the .NET SDK (dotnet)");
    fs::ScopedTempDir dir{"cbcostura"};
    const std::string sdk = fs::to_text(*dotnet);
    const stdfs::path feed = dir.path() / "feed";
    fs::make_dirs(feed);

    fs::write_text(dir.path() / "lib" / "Packed.csproj",
                   "<Project Sdk=\"Microsoft.NET.Sdk\"><PropertyGroup><TargetFramework>net9.0</TargetFramework></PropertyGroup></Project>\n");
    fs::write_text(dir.path() / "lib" / "Lib.cs", "public static class Doubler { public static bool Try(int a, out int b) { b = a * 2; return true; } }\n");
    bt_run({sdk, "build", "-c", "Release", "-nologo", "-v", "q", "--source", fs::to_text(feed), "-o", fs::to_text(dir.path() / "libout")}, dir.path() / "lib");
    const Bytes packed = formats::deflate::compress(fs::read_file(dir.path() / "libout" / "Packed.dll"), -1, formats::deflate::Wrap::raw);
    fs::write_file(dir.path() / "app" / "costura.packed.dll.compressed", packed);
    fs::write_text(dir.path() / "app" / "App.csproj",
                   "<Project Sdk=\"Microsoft.NET.Sdk\"><PropertyGroup><OutputType>Exe</OutputType><TargetFramework>net9.0</TargetFramework></PropertyGroup>\n"
                   "<ItemGroup><Reference Include=\"Packed\"><HintPath>../libout/Packed.dll</HintPath><Private>false</Private></Reference>\n"
                   "<EmbeddedResource Include=\"costura.packed.dll.compressed\" LogicalName=\"costura.packed.dll.compressed\" /></ItemGroup></Project>\n");
    fs::write_text(dir.path() / "app" / "Program.cs", "public static class Program { public static void Main() { int r; if (Doubler.Try(2, out r)) System.Console.WriteLine(r); } }\n");
    bt_run({sdk, "build", "-c", "Release", "-nologo", "-v", "q", "--source", fs::to_text(feed), "-o", fs::to_text(dir.path() / "appout")}, dir.path() / "app");

    // the program alone, as a person has it
    const stdfs::path program = dir.path() / "given" / "App.dll";
    fs::make_dirs(program.parent_path());
    stdfs::copy_file(dir.path() / "appout" / "App.dll", program);

    const stdfs::path out = dir.path() / "out";
    const std::vector<stdfs::path> unpacked = xna::buildable::unpack_costura(program, out / xna::buildable::kReferencesFolder);
    CB_CHECK_EQ(unpacked.size(), std::size_t{1});
    CB_CHECK(!unpacked.empty() && unpacked.front().filename() == "Packed.dll");

    xna::run::Tools tools;   // the built-in decompiler
    xna::run::decompile(program, out, tools, out / xna::buildable::kReferencesFolder);
    std::string main;
    for (const stdfs::directory_entry& e : stdfs::recursive_directory_iterator(out))
        if (e.path().filename() == "Program.cs") main = fs::read_text(e.path());
    CB_CHECK(main.find("Doubler.Try(2, out") != std::string::npos);

    xna::buildable::make_buildable(out, program);
    const xna::buildable::Built built = xna::buildable::build(out, program, dir.path() / "check");
    if (!built.built) testing::record_failure(__FILE__, __LINE__, "not built: " + built.why_not);
    CB_CHECK(built.missing.empty());
    CB_CHECK(built.types_original >= 1);
    CB_CHECK(!stdfs::exists(dir.path() / "check"));   // the build's copy is removed
});
