// period_link.cpp -- see period_link.hpp. The linker is the kernel's (Core.dll's BdLinkProgram).
#include "build/period_link.hpp"

#include <string>
#include <string_view>

#include "tool_calls.hpp"
#include "toolchain/old_names.hpp"
#include "toolchain/wincompiler.hpp"

namespace cb::build::period_link {

bool available() { return tool_calls::calls().available; }

Run link(const std::vector<std::string>& args, const std::filesystem::path& folder, const std::map<std::string, std::string>& environment,
         MemoryFiles* files) {
    return tool_calls::run("the linker", args, folder, environment, [](CbToolRun& run) { return tool_calls::calls().link(&run); }, files);
}

void install() {
    auto run = [](const std::vector<std::string>& args, const std::filesystem::path& folder, const std::map<std::string, std::string>& env) {
        return link(args, folder, env);
    };
    for (const std::string_view name : {toolchain::wincompiler::kLinker, toolchain::old_names::kLinker})
        tool_calls::install({{std::string(name) + ".exe", run}, {std::string(name), run}});
}

}  // namespace cb::build::period_link
