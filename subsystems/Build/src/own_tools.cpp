// own_tools.cpp -- see own_tools.hpp.
#include "build/own_tools.hpp"

#include <algorithm>
#include <cctype>
#include <format>
#include <string_view>

#include "core/env.hpp"
#include "core/error.hpp"
#include "core/fs.hpp"
#include "core/text.hpp"
#include "tool_calls.hpp"

namespace cb::build::own_tools {

namespace {

// What a line of Open Watcom's linker begins with, whole; each may be shortened.
constexpr std::string_view kDirectives[] = {
    "alias",  "anonymousexport", "autosection", "begin",  "commit",  "debug",    "disable", "endlink",   "export",   "file",    "fixedlib", "format",   "import", "include",
    "language", "library",       "libfile",     "libpath", "modfile", "modtrace", "module",  "name",      "namespace", "newsegment", "option", "optlib",   "order",  "path",
    "print",  "reference",       "remark",      "resource", "runtime", "segment", "sort",    "startlink", "symtrace", "system",  "vector",
};

std::string_view first_word(std::string_view text) {
    const auto is_space = [](char c) { return std::isspace(static_cast<unsigned char>(c)) != 0; };
    while (!text.empty()) {
        if (is_space(text.front())) {
            text.remove_prefix(1);
        } else if (text.front() == '#') {       // (a remark)
            text.remove_prefix(std::min(text.find('\n'), text.size()));
        } else {
            return text.substr(0, static_cast<std::size_t>(std::ranges::find_if(text, is_space) - text.begin()));
        }
    }
    return {};
}

bool is_directive(std::string_view word) {
    const std::string w = text::lower(word);
    return !w.empty() && std::ranges::any_of(kDirectives, [&](std::string_view d) { return d.starts_with(w); });
}

}  // namespace

std::map<std::string, std::string> variables() {
    std::map<std::string, std::string> out;
    for (const char* name : {"CL", "LINK", "ML", "INCLUDE", "LIB"})
        if (const auto value = env::get(name)) out[name] = *value;
    return out;
}

bool available() { return tool_calls::calls().available; }

ToolOutcome run(Tool tool, Processor target, const std::vector<std::string>& arguments, const std::filesystem::path& folder,
               const std::map<std::string, std::string>& environment) {
    const bool is_16 = target == Processor::i86;
    const char* const name = tool == Tool::Compiler ? "the compiler" : tool == Tool::Linker ? "the linker" : tool == Tool::Librarian || tool == Tool::ImportLibrarian ? "the librarian" : tool == Tool::Assembler ? "the assembler" : "the resource compiler";
    return tool_calls::run(name, arguments, folder, environment, [&](CbToolRun& given) {
        const tool_calls::Calls& calls = tool_calls::calls();
        switch (tool) {
        case Tool::Linker: return calls.run_own_tool(is_16 ? CB_LINKER_OWN_16 : CB_LINKER_OWN_32, &given);
        case Tool::Librarian: return calls.run_own_tool(is_16 ? CB_LIBRARIAN_OWN_16 : CB_LIBRARIAN_OWN_32, &given);
        case Tool::ImportLibrarian: return calls.run_own_tool(CB_IMPORT_LIBRARIAN_OWN_16, &given);
        case Tool::Assembler: return calls.run_own_tool(CB_ASSEMBLER_X86, &given);
        case Tool::ResourceCompiler: return calls.run_own_tool(is_16 ? CB_RESOURCE_COMPILER_OWN_16 : CB_RESOURCE_COMPILER_OWN_32, &given);
        case Tool::Compiler: break;
        }
        return calls.compile(is_16 ? CB_COMPILER_OWN_16 : CB_COMPILER_OWN_32, &given, nullptr);
    });
}

Call call_of(std::span<const std::string> arguments) {
    Call out;
    if (!arguments.empty() && arguments[0] == "--target") {
        const std::string name = arguments.size() < 2 ? "" : text::lower(arguments[1]);
        if (name != "i86" && name != "i386") throw UsageError(std::format("--target is i86 (16-bit) or i386 (32-bit), not '{}'", name));
        if (name == "i86") out.target = Processor::i86;
        out.has_target = true;
        arguments = arguments.subspan(2);
    }
    out.arguments.assign(arguments.begin(), arguments.end());
    return out;
}

bool are_directives(std::span<const std::string> arguments, const std::filesystem::path& folder) {
    if (arguments.empty()) return false;
    const std::string_view first = first_word(arguments[0]);
    if (!first.starts_with('@')) return is_directive(first);
    std::error_code error;
    std::filesystem::path file = folder / fs::from_text(first.substr(1));
    if (!std::filesystem::is_regular_file(file, error)) file.replace_extension(".lnk");
    return std::filesystem::is_regular_file(file, error) && is_directive(first_word(fs::read_text(file)));
}

}  // namespace cb::build::own_tools
