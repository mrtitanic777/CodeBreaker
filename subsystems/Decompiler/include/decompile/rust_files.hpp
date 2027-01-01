// decompile/rust_files.hpp -- a program that was written in Rust, as Rust: its functions in the source files they were made from.
//
//     const rust_files::Source made = rust_files::source({.image = &image, .places = &places, .order = &order, ...});
//
// The functions are written from their trees (the writer given: translate/backends/rust_native) and put where the program itself says they come from (formats/rust_places):
// "crates/calc/src/parser.rs". One whose code names no file goes to unplaced.rs. The crate's root, <name>.rs, holds what they share and names the files.
// A function Rust cannot say stays in its file as the decompiler's C, in a comment, with the reason.
#pragma once

#include <map>
#include <string>
#include <utility>
#include <vector>

#include "core/arena.hpp"
#include "core/core16_types.hpp"
#include "core/ordered_map.hpp"
#include "formats/pe.hpp"
#include "formats/rust_places.hpp"
#include "l2/ir.hpp"
#include "l2/rust_crate.hpp"

namespace cb::decompile::rust_files {

struct Given {
    const formats::pe::Image* image = nullptr;
    const std::vector<formats::rust_places::Place>* places = nullptr;
    const std::vector<std::string>* order = nullptr;                               // the functions, as they are to be written
    const std::map<std::string, std::uint64_t>* addresses = nullptr;               // ... where each is (the image base included)
    const std::map<std::string, const translate::ir::Node*>* trees = nullptr;
    const OrderedMap<std::string, std::string>* texts = nullptr;                   // ... and its C
    Arena* arena = nullptr;
    translate::rust_crate::Write write;                                            // what writes Rust from the trees
    std::string name;                                                              // the program's, without an extension
};

struct Source {
    std::vector<std::pair<std::string, std::string>> files;   // the root first
    std::string text;                                         // the same crate in one file
    std::size_t written = 0;                                  // functions written as Rust
    std::size_t placed = 0;                                   // functions whose source file the program names
    std::vector<std::string> left;                            // "name: why", of the functions kept as C
};

Source source(const Given& given);

}  // namespace cb::decompile::rust_files
