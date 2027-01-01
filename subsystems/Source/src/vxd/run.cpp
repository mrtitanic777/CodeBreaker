// source/vxd/run.cpp -- the `vxd` command's dispatch (see run.hpp).
#include "source/vxd/run.hpp"

#include <vector>

#include "toolchain/old_names.hpp"

namespace cb::source::vxd {

int run(std::span<const std::string> args, const base::commands::ToolTable& tools) {
    if (!args.empty() && args[0] == toolchain::old_names::kVxdOwnBuild) {
        std::vector<std::string> today(args.begin(), args.end());
        today[0] = "own-build";
        return base::commands::dispatch(tools, today, kVxdUsage);
    }
    return base::commands::dispatch(tools, args, kVxdUsage);
}

}  // namespace cb::source::vxd
