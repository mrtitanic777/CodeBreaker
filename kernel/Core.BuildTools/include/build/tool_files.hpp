// build/tool_files.hpp -- the files an in-process tool (the assembler, the linker) is given in memory,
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
// The tools' file layer asks here first, by the name the operating system would be given (tool_folder::resolve).
#pragma once

#include <cctype>
#include <map>
#include <string>
#include <string_view>
#include <unordered_map>

namespace cb::build::tool_files {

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
