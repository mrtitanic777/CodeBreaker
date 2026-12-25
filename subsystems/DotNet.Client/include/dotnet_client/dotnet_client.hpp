// dotnet_client/dotnet_client.hpp -- CodeBreaker's .NET (DotNet.dll, CbDotNet.h) for the program's own code: the DLL's functions with C++ types.
//
//     dotnet_client::Decompiled d = dotnet_client::run_decompiler({"-l", "c", "Sample.dll"});    // d.exit_code, d.out, d.err
//     dotnet_client::CSharp cs = dotnet_client::write_csharp(units);                             // cs.files, cs.declined
//     cs.write(folder);
//     dotnet_client::assembly_name("Sample.dll");
//
// The DLL is loaded by the first call, from the folder this code is in, and stays loaded; a DLL that is missing or of another version is a
// NotFoundError or IoError that says so. An error inside it is thrown here as the type it had there, with the same text and exit code.
// Everything may be called from several threads at once.
#pragma once

#include <filesystem>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "core/bytes.hpp"
#include "l2/ir.hpp"
#include "l2/restate.hpp"

namespace cb::dotnet_client {

// ---- the decompiler ----

struct Decompiled {
    int exit_code = 0;
    std::string out;   // what ilspycmd writes to its standard output (lines end in CR LF)
    std::string err;
};
// ilspycmd with these arguments (the program's name not among them).
Decompiled run_decompiler(std::span<const std::string> arguments);

// ---- writing C# ----

struct File {
    std::string name;   // "Shapes.cs"
    std::string text;
};
// One thing the writer declined: where (class and method), what kind of construct, why.
struct Declined {
    std::string where;
    std::string kind;
    std::string why;
};
struct CSharp {
    std::vector<File> files;   // one per unit, then the runtime files used
    std::vector<Declined> declined;
    // The files into `dir` (made if need be); their paths.
    std::vector<std::filesystem::path> write(const std::filesystem::path& dir) const;
    // What was declined, one line each: "<where> <kind>: <why>".
    std::vector<std::string> reasons() const;
};
struct CSharpOptions {
    // Java's library and semantics restated as .NET's (translate/rules/java_csharp: csharp_restater). Java units are written only with it.
    translate::l2::Restater restate_java;
    // Where the runtime files (`JavaRt.cs` ...) are.
    std::filesystem::path runtime_dir;
};
// Units of any front end as C#.
CSharp write_csharp(std::span<translate::ir::Node* const> units, const CSharpOptions& options = {});

// ---- reading an assembly ----

struct TypeName {
    std::string name_space;
    std::string name;
};
// The name an assembly gives itself: a file's, or that of one in memory (`file_name` is then only its name).
std::string assembly_name(const std::filesystem::path& file);
std::string assembly_name(const std::filesystem::path& file_name, ByteView image);
// The assemblies it refers to.
std::vector<std::string> assembly_references(const std::filesystem::path& file);
// Its types that are not inside another.
std::vector<TypeName> assembly_types(const std::filesystem::path& file);
// Its resources, each with its bytes (nothing: kept in another file). The bytes are valid during the call only.
void read_resources(const std::filesystem::path& file, const std::function<void(const std::string& name, std::optional<ByteView> bytes)>& visit);

}  // namespace cb::dotnet_client
