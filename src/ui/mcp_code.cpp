// ui/mcp_code.cpp -- the code tools of the MCP server (disasm, xrefs, locate): the engine's reader (engine/code_reader.hpp) behind the Services.
#include <nlohmann/json.hpp>

#include "engine/code_reader.hpp"
#include "ui/mcp_wiring.hpp"

namespace cb::ui::mcp::wiring {

void fill_code(Services& services, const std::shared_ptr<Context>& context) {
    auto reader = std::make_shared<engine::code::Reader>(*context);
    services.disasm = [reader](const std::filesystem::path& p, std::string_view addr, std::int64_t count) { return reader->disasm(p, addr, count); };
    services.xrefs = [reader](const std::filesystem::path& p, std::string_view addr) { return reader->xrefs(p, addr); };
    services.locate = [reader](const std::filesystem::path& p, std::string_view addr) { return reader->locate(p, addr); };
}

}  // namespace cb::ui::mcp::wiring
