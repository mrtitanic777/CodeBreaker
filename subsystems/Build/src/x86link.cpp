// x86link.cpp -- see x86link.hpp. The linker is the kernel's (Core.dll's BdLinkProgram).
#include "build/x86link/x86link.hpp"

#include "core/env.hpp"
#include "tool_calls.hpp"

namespace cb::build::x86link {

bool available() { return tool_calls::calls().available; }

bool is_chosen() {
    const std::string choice = env::get("CB_WLINK").value_or("");
    return choice == "x86link" || choice == "exe";
}

Run link(const std::vector<std::string>& args, const std::filesystem::path& folder, const std::map<std::string, std::string>& environment,
         MemoryFiles* files) {
    return tool_calls::run("x86link", args, folder, environment, [](CbToolRun& run) { return tool_calls::calls().link(&run); }, files);
}

void install() {
    auto run = [](const std::vector<std::string>& args, const std::filesystem::path& folder, const std::map<std::string, std::string>& env) {
        return link(args, folder, env);
    };
    tool_calls::install("CB_WLINK", {{"wlink.exe", run}, {"wlink", run}});
}

}  // namespace cb::build::x86link
