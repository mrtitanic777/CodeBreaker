// build/tool_files.hpp -- the files an in-process tool (the compilers of build/x86cc, the linker of build/x86link) is given in memory,
// and those it makes there: a compile whose source, header and object never reach the disk. A build of a few thousand functions is as
// many sources and objects, each of them written, opened and looked through by the computer's virus scanner -- which cost more than
// compiling them.
//
//     tool_files::Table table;
//     table.give(tool_folder::resolve("f0001.c"), text);
//     table.keeps_made = true;
//     const tool_files::Scope in(table);      // for the run on this thread, inside its tool_folder::Scope
//     ...                                     // table.made: what it wrote, by full name
//
// The tools' file layer asks here first, by the name the operating system would be given (tool_folder::resolve). Only the C++ library
// is used, so the vendored sources (compiled with their own macros) may include it.
#pragma once

#include <cctype>
#include <cstddef>
#include <cstring>
#include <map>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace cb::build::tool_files {

// A file being read: its bytes (the caller's, good for the whole run) and the place reached.
struct Reading {
    std::string_view bytes;
    std::size_t at = 0;

    std::size_t read(void* to, std::size_t size) {
        const std::size_t n = at >= bytes.size() ? 0 : (size < bytes.size() - at ? size : bytes.size() - at);
        if (n != 0) std::memcpy(to, bytes.data() + at, n);
        at += n;
        return n;
    }
};

class Table {
public:
    void give(std::string_view name, std::string_view bytes) { given_.insert_or_assign(folded(name), bytes); }
    const std::string_view* find(std::string_view name) const {
        if (given_.empty()) return nullptr;
        const auto it = given_.find(folded(name));
        return it == given_.end() ? nullptr : &it->second;
    }

    bool keeps_made = false;                    // an object is kept in `made`, not written
    std::map<std::string, std::string> made;
    std::vector<Reading> open;                  // the linker's open files (a handle is a place here: x86link/base/fileio.cpp)

private:
    // (Windows' names: either slash, any case)
    static std::string folded(std::string_view name) {
        std::string out(name);
        for (char& c : out) c = c == '/' ? '\\' : static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return out;
    }
    std::unordered_map<std::string, std::string_view> given_;
};

// The table of the run on this thread; null: every file is the disk's.
inline Table*& slot() {
    static thread_local Table* table = nullptr;
    return table;
}

inline const std::string_view* find(std::string_view name) { return slot() == nullptr ? nullptr : slot()->find(name); }

class Scope {
public:
    explicit Scope(Table& table) : before_(slot()) { slot() = &table; }
    ~Scope() { slot() = before_; }
    Scope(const Scope&) = delete;
    Scope& operator=(const Scope&) = delete;

private:
    Table* before_;
};

}  // namespace cb::build::tool_files
