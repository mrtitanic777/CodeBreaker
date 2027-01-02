// build/switch_word.hpp -- whether a word of a tool's command line is a switch or a file. Microsoft's tools begin a switch with '/', and so does a file's whole
// name on a system other than Windows: there /home/me/a.c is a file, and /c, /Fo/home/me/a.obj and /I/usr/include are switches.
#pragma once

#include <filesystem>
#include <string_view>
#include <system_error>

#include "core/sys.hpp"

namespace cb::build {

// '/' and the name of a folder that is there, with more behind it; or a file that is there.
inline bool is_whole_name(std::string_view word) {
    if (sys::kWindows || word.size() < 2 || word[0] != '/') return false;
    std::error_code error;
    const std::size_t second = word.find('/', 1);
    if (second == std::string_view::npos) return std::filesystem::is_regular_file(std::filesystem::path(word), error);
    return std::filesystem::is_directory(std::filesystem::path(word.substr(0, second)), error);
}

inline bool is_switch_word(std::string_view word) { return !word.empty() && (word[0] == '-' || (word[0] == '/' && !is_whole_name(word))); }

// In a line that is read letter by letter, where a '/' begins a switch even right behind a name (a.obj/NOD): whether the '/' at `at` belongs to a name instead,
// of which `before` is read already.
inline bool is_slash_of_name(std::string_view line, std::size_t at, std::string_view before) {
    if (sys::kWindows) return false;
    if (before.empty()) return is_whole_name(line.substr(at, line.find_first_of(" \t\r\n,;+", at) - at));
    std::error_code error;
    return before[0] == '/' ? std::filesystem::is_directory(std::filesystem::path(before), error) : before.find('.') == std::string_view::npos || before.starts_with('.');
}

}  // namespace cb::build
