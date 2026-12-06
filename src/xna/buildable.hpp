// xna/buildable.hpp -- a .NET program's decompiled project made to build, and the build that proves it.
//
// ILSpy (dotnet/decompiler, ported byte for byte) writes the project ilspycmd writes. Three things in that project keep it from building as it is,
// and they are ILSpy's own, so they are put right here, after it, not in the port:
//   - a program packed by Costura.Fody carries the assemblies it uses as resources (costura.<name>.dll.compressed: raw deflate). Without them
//     the decompiler cannot see the signatures it calls (an `out` comes back as `ref`, an IntPtr as object), so they are unpacked first and
//     given to the decompiler as its reference folder (unpack_costura), and the project refers to them there;
//   - a stream resource (a .wav) is written into the .resx as if it were a serialized object, which no resource compiler reads back: it
//     becomes a file beside the project and a ResXFileRef, as Visual Studio keeps one;
//   - the project names the retired Microsoft.NET.Sdk.WindowsDesktop SDK and leaves out the WPF assemblies a WinForms program may also use.
//
//     xna::buildable::unpack_costura(program, out / "references");
//     xna::run::decompile(program, out, tools, out / "references");
//     xna::buildable::make_buildable(out, program);
//     const xna::buildable::Built built = xna::buildable::build(out, program, scratch);
#pragma once

#include <cstddef>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace cb::xna::buildable {

// The folder, beside the project, that the unpacked assemblies go in (and the project's HintPaths point into).
inline constexpr const char* kReferencesFolder = "references";

// The assemblies Costura packed into `assembly`, written to `dir` as <assembly name>.dll (satellite resource assemblies are left out).
// Answers the files written; none when nothing is packed. FormatError when a packed stream does not inflate.
std::vector<std::filesystem::path> unpack_costura(const std::filesystem::path& assembly, const std::filesystem::path& dir);

// What make_buildable changed, for the note.
struct Changes {
    std::size_t stream_resources = 0;   // stream resources written as files
    std::size_t references_added = 0;   // assembly references the project lacked
    std::size_t hint_paths = 0;         // references pointed at the unpacked assemblies
    bool sdk_renamed = false;           // Microsoft.NET.Sdk.WindowsDesktop -> Microsoft.NET.Sdk
};

// The decompiled project in `project_dir` (one .csproj) of `assembly` made to build: see the head of this file. Running it twice changes nothing more.
Changes make_buildable(const std::filesystem::path& project_dir, const std::filesystem::path& assembly);

// The proof: the project built (a copy of it, in `scratch`, which is removed after) and its assembly set beside the original's.
struct Built {
    bool built = false;
    std::string why_not;                // not built: why (no .NET SDK, the build failed and its first errors)
    std::size_t errors = 0;             // compile errors when it failed
    std::size_t types_original = 0;     // top-level types the original defines (compiler-generated ones aside)
    std::size_t types_rebuilt = 0;      // the same, of the rebuilt assembly
    std::vector<std::string> missing;   // the original's types the rebuilt one does not define (namespace.name)
    std::filesystem::path assembly;     // the rebuilt assembly (inside scratch: gone once build returns unless keep is set)
};

// The .NET SDK's `dotnet`, if one is on this computer.
std::optional<std::filesystem::path> find_dotnet();

// Builds the project in `project_dir` offline with the .NET SDK, retargeting a .NET Framework project to the newest Framework whose reference
// assemblies are installed when its own are not, and compiling its .resx with the Framework's ResGen (the SDK cannot embed non-string
// resources for the Framework without a package). `keep`: the rebuilt assembly is copied there.
Built build(const std::filesystem::path& project_dir, const std::filesystem::path& assembly, const std::filesystem::path& scratch,
            const std::optional<std::filesystem::path>& keep = std::nullopt);

// One line for the person: "Built: 263 of 263 types" / "Not built: ...".
std::string summary(const Built& built);

}  // namespace cb::xna::buildable
