// app/mcp_program.cpp -- the command table and what a file is, for the MCP server (app/mcp_program.hpp).

#include "app/mcp_program.hpp"

#include <memory>
#include <filesystem>
#include <nlohmann/json.hpp>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "app/commands.hpp"
#include "app/reach_command.hpp"
#include "app/verbs.hpp"
#include "core/json.hpp"
#include "coverage/reach.hpp"
#include "platforms/package.hpp"

namespace cb::app {

ui::mcp::Program mcp_program() {
    ui::mcp::Program p;
    p.usage = [] { return CommandTable().usage(); };
    p.command_names = [] {
        std::vector<std::string> names;
        for (const CommandDoc& d : command_docs()) names.emplace_back(d.name);
        return names;
    };
    p.command_help = [](std::string_view command) -> std::optional<std::pair<std::string, std::string>> {
        const CommandDoc* d = find_command_doc(command);
        if (d == nullptr) return std::nullopt;
        if (verbs::is_verb(d->name)) return std::pair<std::string, std::string>{"codebreaker " + std::string(d->name), verbs::help(d->name)};   // a verb: what it picks, its options, its old names
        return std::pair<std::string, std::string>{"codebreaker " + std::string(d->name), std::string(d->synopsis) + "\n\n" + std::string(d->summary) + "\n"};
    };
    auto registry = std::shared_ptr<platforms::Registry>(reach_command::standard_registry());
    p.reach_describe = [registry](const std::filesystem::path& file) -> Json {
        coverage::reach::Services reach;
        reach.identify_platform = coverage::reach::identify_with(*registry);
        const coverage::reach::Described d = coverage::reach::describe(file, reach);
        Json out{{"found", d.found}, {"platform", d.platform}, {"lane", d.lane ? Json(*d.lane) : Json(nullptr)}, {"family", d.family}};
        if (!d.language.empty()) out["language"] = d.language;   // (a native program: the language it was written in, with the evidence at `triage`)
        return out;
    };
    return p;
}

}  // namespace cb::app
