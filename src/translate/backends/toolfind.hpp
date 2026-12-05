// translate/backends/toolfind.hpp -- where the project's own copies of the proving toolchains live: forwards to core/tools.hpp.
#pragma once

#include <filesystem>
#include <optional>
#include <string_view>

#include "core/tools.hpp"

namespace cb::translate::backends::toolfind {

using cb::tools::in_toolchains;
using cb::tools::on_path;
using cb::tools::windows_toolchain_program;

// Visual Studio's vcvars64.bat (CB_VCVARS, else the latest Visual Studio's): the linkers of swiftc and ldc2 are run where it has set the environment.
// nullopt: there is none on this machine.
inline std::optional<std::filesystem::path> vcvars() { return cb::tools::vcvars64(); }

}  // namespace cb::translate::backends::toolfind
