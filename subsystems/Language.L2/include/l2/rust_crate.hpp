// l2/rust_crate.hpp -- a program's functions as Rust, as what writes them (translate/backends/rust_native) hands them to what lays them out as files
// (decompile/rust_files).
#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "core/arena.hpp"
#include "l2/ir.hpp"

namespace cb::translate::rust_crate {

struct Function {
    std::string name;
    std::string text;          // the function; empty: not written
    std::string why;           // ... and why
    bool by_blocks = false;    // its jumps are written as numbered blocks
};

struct Crate {
    std::string shared;                 // what every file uses: the structures, the globals, the functions that are not the program's, a helper
    std::vector<Function> functions;    // in the order given
};

struct Options {
    // The program's bytes at an address, for the first value of a global. None: the address is not in the file, and the global starts as zero.
    std::function<std::optional<std::string>(std::uint64_t address, std::size_t bytes)> data;
    // What an address handed to a call is, to be said beside it ("src/main.rs:12:5", a place a panic is given). Empty: nothing.
    std::function<std::string(std::uint64_t address)> note;
};

// Each function's name and its tree (a MethodDecl; null: none).
using Trees = std::vector<std::pair<std::string, const ir::Node*>>;
using Write = std::function<Crate(Arena& arena, const Trees& functions, const Options& options)>;

}  // namespace cb::translate::rust_crate
