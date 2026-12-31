// Libraries of objects: each gives the module that defines a name.
#pragma once

#include <cstddef>
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "build/link/object_module.hpp"

namespace cb::build::linking {

// A library's name as two of them are compared: without its folder and .lib, in small letters.
std::string plain_library_name(std::string_view path);
// The file that is meant: with .lib, if the name has no ending.
std::string library_file_name(const std::string& name);

class Library {
public:
    // `name`: as the link names it. Fault: it is not a library that can be read.
    Library(std::string name, Bytes file, bool is_case_exact);

    const std::string& name() const { return name_; }
    // Whether the bytes begin as those of a library do.
    static bool is_one(ByteView file);
    std::size_t size() const { return modules_.size(); }
    // The number of the module that has the name; the numbers are in the order of the file.
    std::optional<std::size_t> find(const std::string& symbol) const;
    // The same for a function that the module does not have itself, but says to be in a DLL.
    std::optional<std::size_t> find_import(const std::string& symbol) const;
    ObjectModule module(std::size_t number) const;
    // Which modules this one needs, as the library's extended dictionary says it. It does not know all of them, and not every library has one.
    std::vector<std::size_t> needs(std::size_t number) const;

private:
    void read_modules();
    void read_extended_dictionary(std::size_t page);
    void read_archive();
    std::string key(const std::string& symbol) const;

    std::string name_;
    Bytes file_;
    bool is_case_exact_;
    bool is_archive_ = false;                           // of COFF objects
    struct Extent {
        std::size_t begin = 0, end = 0;
        std::string name;                               // in an archive
    };
    std::vector<Extent> modules_;
    std::vector<std::vector<std::size_t>> needs_;       // by module; empty: there is no extended dictionary
    std::map<std::string, std::size_t> defines_;        // by key()
    std::map<std::string, std::size_t> imports_;        // those of defines_ that are in DLLs
};

// The libraries of a link, in the order in which they are searched.
class Libraries {
public:
    using Read = std::function<std::optional<Bytes>(const std::string& file)>;

    Libraries(Read read, std::vector<std::string> folders, bool is_case_exact) : read_(std::move(read)), folders_(std::move(folders)), is_case_exact_(is_case_exact) {}

    // False: there is no such file. A library is there once, however often it is asked for.
    bool add(const std::string& name);
    const std::vector<Library>& all() const { return all_; }
    // Where each of them was found.
    const std::vector<std::string>& paths() const { return paths_; }

private:
    Read read_;
    std::vector<std::string> folders_;
    bool is_case_exact_;
    std::vector<Library> all_;
    std::vector<std::string> paths_;
};

}  // namespace cb::build::linking
