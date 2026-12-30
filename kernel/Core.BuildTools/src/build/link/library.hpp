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

class Library {
public:
    // `name`: as the link names it. Fault: it is not a library that can be read.
    Library(std::string name, Bytes file, bool is_case_exact);

    const std::string& name() const { return name_; }
    // The number of the module that has the name; the numbers are in the order of the file.
    std::optional<std::size_t> find(const std::string& symbol) const;
    ObjectModule module(std::size_t number) const;

private:
    void read_modules();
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
    std::map<std::string, std::size_t> defines_;        // by key()
};

// The libraries of a link, in the order in which they are searched.
class Libraries {
public:
    using Read = std::function<std::optional<Bytes>(const std::string& file)>;

    Libraries(Read read, std::vector<std::string> folders, bool is_case_exact) : read_(std::move(read)), folders_(std::move(folders)), is_case_exact_(is_case_exact) {}

    // False: there is no such file. A library is there once, however often it is asked for.
    bool add(const std::string& name);
    const std::vector<Library>& all() const { return all_; }

private:
    Read read_;
    std::vector<std::string> folders_;
    bool is_case_exact_;
    std::vector<Library> all_;
};

}  // namespace cb::build::linking
