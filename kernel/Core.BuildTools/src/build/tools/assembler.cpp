// build/tools/assembler.cpp -- see tools.hpp. The host of WinCompiler's own assembler (build/masm).
#include "build/masm/run.hpp"
#include "build/tool_folder_scope.hpp"
#include "build/tools.hpp"
#include "build/tools/ide_host.hpp"

namespace cb::build::tools {

Run assemble(const std::vector<std::string>& args, const std::filesystem::path& folder, const Environment& environment) {
    const tool_folder::Scope in(tool_folder::folder_text(folder, "the own assembler"));
    own_masm::Result done = own_masm::assemble(args, [&](const char* name) { return owide::environment_value(environment, name); });
    return {done.exit_code, std::move(done.out), std::move(done.err)};
}

}  // namespace cb::build::tools
