// build/tools/linker.cpp -- see tools.hpp. The host of WinCompiler's own linker (build/link).
#include "build/link/linker.hpp"
#include "build/tools.hpp"
#include "build/tools/environment.hpp"
#include "build/tools/x86link_run.hpp"
#include "core/text.hpp"

namespace cb::build::tools {

Run link(const std::vector<std::string>& args, const std::filesystem::path& folder, const Environment& environment) {
    if (variable(environment, "CB_WLINK").value_or("") == "x86link") return run_x86link(args, folder, environment);
    const std::string said = variable(environment, "LIB").value_or("");
    std::vector<std::string> folders;
    for (const std::string_view f : text::split(said, ';'))
        if (!f.empty()) folders.emplace_back(f);
    return linking::link(args, folder, folders);
}

}  // namespace cb::build::tools
