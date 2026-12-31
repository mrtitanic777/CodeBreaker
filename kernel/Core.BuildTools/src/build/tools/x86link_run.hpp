// build/tools/x86link_run.hpp -- one link by x86link, the linker that came from OpenWatcom (CB_WLINK=x86link asks for it).
#pragma once

#include "build/tools.hpp"

namespace cb::build::tools {

Run run_x86link(const std::vector<std::string>& args, const std::filesystem::path& folder, const Environment& environment);

}  // namespace cb::build::tools
