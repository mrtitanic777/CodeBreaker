// translate/dotnet/judge.hpp -- the C# side of the judge for whole programs (translate/program_judge.hpp): compiled with the installed .NET SDK's csc
// and run on its runtime, no restore.
//
//     program_judge::Run r = judge::csharp(judge::CSharpToolchain::of(sdk), {"Prog.cs"}, work);
#pragma once

#include <chrono>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "translate/dotnet/package.hpp"
#include "translate/program_judge.hpp"

namespace cb::translate::dotnet::judge {

using program_judge::Run;

// Compile C# files with the SDK's csc and run the program on the installed runtime (`main`: the class whose Main is the
// entry point, where several have one).
struct CSharpOptions {
    std::vector<std::string> args;
    std::chrono::seconds timeout = program_judge::kTimeout;
    std::string name = "Program";
    std::optional<std::string> main;
    bool allow_unsafe = false;   // -unsafe+ (a translation of C writes pointers)
};
// What the adapter needs of a .NET toolchain: a compiler and a runner. `of` is the installed SDK (which must outlive
// the toolchain made from it).
struct CSharpToolchain {
    std::function<Compiled(const CompileOptions&)> compile;
    std::function<RunResult(const std::filesystem::path& dll, const RunOptions&)> run;
    static CSharpToolchain of(const Sdk& sdk);
};
Run csharp(const CSharpToolchain& tools, const std::vector<std::filesystem::path>& files, const std::filesystem::path& work,
           const CSharpOptions& options = {});

}  // namespace cb::translate::dotnet::judge
