// build/tool_folder.hpp -- the folder an in-process tool (the compilers of build/x86cc, the linker of build/x86link) opens its
// files in.
//
// The tools were programs: every relative name they were given meant "in the folder I was started in". Run inside this process
// they must not move the process's working folder for that (the other threads of the process use relative paths too), so each
// run is given its folder and the tool's file layer resolves the names at the point where it meets the operating system:
//
//     const tool_folder::Scope in(tool_folder::folder_text(folder));          // build/tool_folder_scope.hpp
//     ...
//     std::FILE* f = std::fopen(tool_folder::resolve(name).c_str(), "rb");   // in the vendored file layer
//
// The folder belongs to the thread that runs the tool, so two runs on two threads, each in a folder of its own, never see each
// other's. Only <string> and the C headers are used, so the vendored sources (compiled with their own macros) may include it.
// The tools write names as Windows does on every system; resolve() gives the name this one opens (core/dos_name.hpp).
#pragma once

#include <cctype>
#include <cerrno>
#include <cstddef>
#include <cstring>
#include <string>
#include <utility>

#include "core/dos_name.hpp"

namespace cb::build::tool_folder {

// The folder of the run on this thread: absolute, in the form getcwd gives, no trailing separator; empty outside a run.
inline std::string& slot() {
    static thread_local std::string folder;
    return folder;
}

// A name a path does not start from the folder for: rooted ("\x", "/x", "\\server\x") or with a drive ("C:\x", "C:x").
inline bool is_rooted(const char* name) {
    if (name[0] == '\\' || name[0] == '/') return true;
    return std::isalpha(static_cast<unsigned char>(name[0])) != 0 && name[1] == ':';
}

// `name` as the operating system should see it: a relative name is made absolute against the run's folder; any other name,
// and every name outside a run, is as it was given.
inline std::string resolve(const char* name) {
    if (name == nullptr) return std::string();
    const std::string& folder = slot();
    if (folder.empty() || name[0] == '\0' || is_rooted(name)) return fs::dos_name(name);
    std::string out = folder;
    if (out.back() != '\\' && out.back() != '/') out += '\\';
    out += name;
    return fs::dos_name(std::move(out));
}

// getcwd for the tool: the run's folder (null, and errno set as getcwd sets it, when it does not fit in `size` bytes).
inline char* current_folder(char* buffer, std::size_t size) {
    const std::string& folder = slot();
    if (folder.empty()) {
        errno = ENOENT;
        return nullptr;
    }
    if (buffer == nullptr || folder.size() + 1 > size) {
        errno = ERANGE;
        return nullptr;
    }
    std::memcpy(buffer, folder.c_str(), folder.size() + 1);
    return buffer;
}

// One run's folder, given for the length of the scope (and what it replaced given back after it).
class Scope {
public:
    explicit Scope(std::string folder) : before_(std::move(slot())) { slot() = std::move(folder); }
    ~Scope() { slot() = std::move(before_); }
    Scope(const Scope&) = delete;
    Scope& operator=(const Scope&) = delete;

private:
    std::string before_;
};

}  // namespace cb::build::tool_folder
