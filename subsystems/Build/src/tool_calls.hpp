// tool_calls.hpp -- the kernel's build tools (Core.dll's Bd functions, CbBuild.h) as x86cc.cpp and period_link.cpp call them.
#pragma once

#include <filesystem>
#include <functional>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "CbBuild.h"
#include "build/memory_files.hpp"
#include "build/tool_run.hpp"

namespace cb::build::tool_calls {

struct Calls {
    decltype(&BdQueryTools) query = nullptr;
    decltype(&BdCompileSource) compile = nullptr;
    decltype(&BdLinkProgram) link = nullptr;
    decltype(&BdRunOwnTool) run_own_tool = nullptr;
    bool available = false;     // a kernel beside this program, with the tools in it
    std::string compilers;      // what its compilers are made of
    std::string own_compiler, own_linker, own_assembler;   // ... and CodeBreaker's own tools
};
const Calls& calls();

using Environment = std::map<std::string, std::string>;

// One run: `call` is the kernel's function, given the run. `files`: what it reads from memory, and its object left there. Throws Error, `tool` first in its text, when the tool did not run.
ToolOutcome run(const char* tool, const std::vector<std::string>& args, const std::filesystem::path& folder, const Environment& environment,
               const std::function<CbStatus(CbToolRun&)>& call, MemoryFiles* files = nullptr);

using RunFn = std::function<ToolOutcome(const std::vector<std::string>& args, const std::filesystem::path& folder, const Environment& environment)>;

// From now on process::run runs each program named in `programs` (lower case, with and without .exe) with its function instead
// of starting it, unless the process's variable `choice` is "exe".
void install(const char* choice, std::vector<std::pair<std::string, RunFn>> programs);

}  // namespace cb::build::tool_calls
