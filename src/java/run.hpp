// java/run.hpp -- the Java transpiler's tools: a Java program as C++03, and what its console port needs.
//
//     codebreaker java <tool> [arguments]      (`codebreaker java <tool> --help` for a tool's options)
//
//   Transpile       port (the whole job from one input), convert, decompile, scaffold, signatures
//   Judge, report   report, worklist, bugfix-ledger, apimap
//   Console port    sdk, platform-config, assets, xact, achievements, project-layout, vcxproj, build, debug
//   Rewrites of an emitted tree
//                   reflect-factories, scan-project
//   And what a project adds (java/projects/package.hpp): its own tools (listed where it says), and options on the tools above.
//
// This module is the tool table: every tool's name, summary, options and positionals declared for cb::cli (so the parse,
// the validation of choices and the help are ours), and the dispatch. A tool whose module lives in this tree runs here
// (apimap, bugfix-ledger, debug, reflect-factories); the others are run by what the tool's owning module provides through
// `Tools` -- an open extension point, filled as those modules arrive in this tree and wired by the app that owns the
// command table. A tool nobody provides is an UnsupportedError that names it.
//
// Exit codes follow docs/development/cpp-guide.md, section 6: 0 success, 1 the tool ran and reports a problem (an unmapped symbol, a rewrite whose
// anchor was not found), 2 usage (a missing or wrong argument), 3 the SDK gate refused, 4 the decompile backend failed.
#pragma once

#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "core/cli.hpp"

namespace cb::java::run {

// An option whose value must be one of a list (checked before the handler runs).
struct Choice {
    std::string option;                 // the option or positional name
    std::vector<std::string> allowed;
};

// A tool a project adds to the table: declared like the built-in ones, and listed after the tool named by `after` (the
// end of its area's tools when that tool is not in the table).
struct Tool {
    std::string name;
    std::string summary;
    std::string area;
    std::vector<cli::Param> params;
    std::vector<Choice> choices;
    cli::Handler handler;
    std::string after;
};

// An option a project adds to a tool of the table (`tool`), with the values it takes when it is a choice.
struct ToolOption {
    std::string tool;
    cli::Option option;
    std::vector<std::string> allowed;   // empty: any value
    std::string key;                    // the project option the value sets ("edition"); empty: none
};

// The tools that are not built in, by tool name ("convert"): each takes the tool's parsed command line and returns the
// exit code. Choices of an option (--edition, --layout ...) are validated before a handler is called.
struct Tools {
    std::map<std::string, cli::Handler, std::less<>> handlers;
    std::vector<Tool> project_tools;           // the tools the projects add
    std::vector<ToolOption> project_options;   // the options the projects add to the tools above
};

// The tool names, in the order `java` lists them: the built-in tools and `tools`' project tools.
std::vector<std::string> tool_names(const Tools& tools = {});

// The `java` command: a subcommand for every tool.
cli::Command command(const Tools& tools = {});

// `codebreaker java <args...>`: `args` are the words after `java`. With no tool named it prints the tool list and returns 2.
int main(const std::vector<std::string>& args, const Tools& tools = {});

}  // namespace cb::java::run
