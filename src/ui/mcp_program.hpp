// ui/mcp_program.hpp -- what the MCP server needs from the program above ui: its command table and what a file is.
//
// The command table and the platform registry live in app, which links ui; ui cannot reach up for them. The app fills a Program
// (app/mcp_program.hpp) and hands it down in the Environment of each command that starts a server (mcp, serve, report), and
// mcp::standard_services copies it into the Services the tools answer from.

#pragma once

#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "core/json_fwd.hpp"

namespace cb::ui::mcp {

// What only the program above ui answers: its command table and what a file is (the platforms the program is built with). The app fills
// it (app/mcp_program.hpp) and hands it down with each command that starts a server; ui never reaches up for it.
struct Program {
    std::function<std::string()> usage;
    std::function<std::vector<std::string>()> command_names;
    std::function<std::optional<std::pair<std::string, std::string>>(std::string_view command)> command_help;
    std::function<Json(const std::filesystem::path&)> reach_describe;
};

}  // namespace cb::ui::mcp
