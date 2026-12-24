// app/mcp_program.hpp -- what the MCP server needs from app: the command table and what a file is (ui/mcp_program.hpp).
//
//     table.set(ui::mcp_command::command(ui::mcp_command::Environment{config, corpus, {}, app::mcp_program()}));

#pragma once

#include "ui/mcp_program.hpp"

namespace cb::app {

// The usage text, the commands' names and one command's help from the command table and its catalog, and what a file is by the
// platforms the program is built with (reach_command::standard_registry, made on first use).
ui::mcp::Program mcp_program();

}  // namespace cb::app
