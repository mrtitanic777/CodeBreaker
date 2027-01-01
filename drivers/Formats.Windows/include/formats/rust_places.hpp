// formats/rust_places.hpp -- the source files a Rust program was made of, and the places in them its code names.
//
//     const std::vector<rust_places::Place> places = rust_places::find(image);      // {0x1400a2310, "crates/calc/src/parser.rs", 212, 17}
//     const auto files = rust_places::files_of(image, places, starts);              // function -> the file it was written in
//
// Code that can panic (an index, an unwrap, an addition that is checked) hands the panic its place in the source: a record of the file's name, the line
// and the column, which the compiler leaves in the program's data whether or not it is stripped. A function that refers to such a record was made from
// that file, or has code of that file's inlined: a function of the program's own names the standard library's files as well. So the file said for it is
// the one it names most among the program's own; a library's only where it names none of them, the standard library's only where it names nothing else.
#pragma once

#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "formats/pe.hpp"

namespace cb::formats::rust_places {

struct Place {
    std::uint64_t address = 0;   // the record's, image base included
    std::string file;            // as the compiler was given it: "src/main.rs", "/home/me/.cargo/registry/src/index.crates.io-.../png-0.17.16/src/filter.rs"
    std::uint32_t line = 0, column = 0;
};

// The records of a 64-bit program, by address. Empty for one that is not Rust's.
std::vector<Place> find(const pe::Image& image);

enum class Whose { Program, Library, Standard };
Whose whose(std::string_view file);
// A file's path for a folder of sources: "crates/calc/src/parser.rs", "library/png-0.17.16/src/filter.rs", "standard/core/src/str/mod.rs". It never
// leaves the folder it is put in.
std::string path_of(std::string_view file);

struct Source {
    std::string file;              // as Place::file
    std::vector<Place> places;     // the function's places in that file, by line
};
// {function: the file it was written in}, for those of `starts` (RVAs, in order) whose code refers to a place.
std::map<std::uint32_t, Source> files_of(const pe::Image& image, const std::vector<Place>& places, const std::set<std::uint32_t>& starts);

}  // namespace cb::formats::rust_places
