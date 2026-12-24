// translate/backends/fsharp_build.hpp -- F# source built with the .NET SDK's own compiler (fsc.dll, FSharp.Core.dll in the SDK's FSharp folder), no project and no
// restore: the references are the targeting pack's, the runtime the installed one (translate/dotnet/package.hpp).
#pragma once

#include <filesystem>
#include <optional>
#include <string>

#include "translate/dotnet/package.hpp"

namespace cb::translate::backends::fsharp_l2 {

// Whether the SDK has the F# compiler.
bool available(const dotnet::Sdk& sdk);

// Builds `source` (a .fs file) into `folder`/Program.dll, with FSharp.Core.dll beside it and a runtimeconfig. nullopt on success, else the compiler's first errors.
std::optional<std::string> build(const dotnet::Sdk& sdk, const std::filesystem::path& source, const std::filesystem::path& folder);

}  // namespace cb::translate::backends::fsharp_l2
