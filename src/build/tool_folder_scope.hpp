// build/tool_folder_scope.hpp -- the host side of tool_folder.hpp: a run's folder, made the form the tool's file layer wants.
#pragma once

#include <filesystem>
#include <string>
#include <system_error>

#include "build/tool_folder.hpp"
#include "core/error.hpp"

namespace cb::build::tool_folder {

// `folder` (empty: the process's) as the tool sees it: absolute, native separators, no trailing separator. The tools work in
// the narrow (ANSI) form of a name, as the programs did; a folder that form cannot hold is an error, not a different folder.
inline std::string folder_text(const std::filesystem::path& folder, const char* tool) {
    std::error_code ec;
    std::filesystem::path whole = folder.empty() ? std::filesystem::current_path(ec) : std::filesystem::absolute(folder, ec);
    if (ec) whole = folder;
    whole = whole.lexically_normal();
    whole.make_preferred();
    std::string text = whole.string();
    while (text.size() > 3 && (text.back() == '\\' || text.back() == '/')) text.pop_back();
    if (std::filesystem::path(text).lexically_normal() != whole.lexically_normal()) {
        throw Error(std::string(tool) + ": the folder " + text + " cannot be named in the tool's character set");
    }
    return text;
}

}  // namespace cb::build::tool_folder
