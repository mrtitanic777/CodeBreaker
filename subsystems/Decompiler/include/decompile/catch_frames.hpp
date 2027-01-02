// decompile/catch_frames.hpp -- the `try { } catch () { }` of 32-bit programs of Visual C++ 2 to 6, shown to the decompiler and written from what it makes of it.
//
// Such a function keeps a number, its state, at [ebp - 4], and a table (symbols/cpp_eh.hpp) says in which states an exception is caught, by which code.
// That code is a piece of the function: it works on the function's frame, and hands the address where the function goes on to the runtime
// (`mov eax, 40268Eh / ret`). Nothing in the program goes to it. Read as a function of its own, and put into the other one afterwards, it said
// neither where the function goes on behind it nor what the two of them have in common: a variable only the catch reads was gone.
//
// So the decompiler is given other bytes for such a function (`bytes` lines before the module's own, as try_frames.hpp does for `__try`): a store of a state
// that begins a `try` is a jump to a marker in memory of its own, which stores 1 to a cell and asks for each catch, in the word behind, whether its
// code runs; one that ends it stores 0 to another; and the catch's `mov eax / ret` is a jump to where it goes on. A local that the catch uses and the `try`
// changes is given to a function of no name in the original (tries::kKeeps) on the way to the catch: it stays in the frame then. write() makes the statement of the cells.
#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <set>
#include <span>
#include <string>
#include <vector>

#include "core/arena.hpp"
#include "decompile/describe.hpp"
#include "formats/pe.hpp"
#include "l2/ir.hpp"
#include "symbols/cpp_eh.hpp"

namespace cb::decompile::catches {

using describe::Va;

struct Marker {
    bool enters = false;        // a `try` begins here; else one ends
    std::size_t block = 0;      // which of the frame's
    Va cell = 0;                // stored to. Where one begins, two words for each of its catches are behind it: whether its code runs, and the object it is given (or its address)
    Va asks(std::size_t handler) const { return cell + 4 + 8 * static_cast<Va>(handler); }
    Va object(std::size_t handler) const { return cell + 8 + 8 * static_cast<Va>(handler); }
};

struct Frame {
    std::vector<Marker> markers;
    std::vector<symbols::cpp_eh::TryBlock> tries;
};

struct Shown {
    std::map<Va, Frame> frames;           // by function
    std::map<Va, std::string> refused;    // the functions with a `try` that are left as they are, and why
    std::set<Va> handlers;                // the catches' code in those shown: part of them, no function
    std::vector<std::string> lines;       // the description's lines, to come before its first `bytes` line
    Va memory = 0;                        // where the cells begin: what is from there on is no address of the program
};

// The functions of `functions` whose `try` can be shown so; the bytes are written to a file in `outdir`.
Shown show(const formats::pe::Image& image, std::span<const Va> functions, const std::filesystem::path& outdir);

struct Writing {
    Arena& arena;
    std::function<translate::ir::TypeP(const symbols::cpp_eh::Handler&)> type;   // what a catch catches (none for `...`)
    std::function<bool(const translate::ir::Node& call)> throws;                 // whether an exception can come out of a call
};

// The markers in a function's L2 written as `try` and `catch`. "" when that is done; else what is in the way, and the catches are taken out of the
// function, which stays one that compiles.
std::string write(translate::ir::Node* function, const Frame& frame, const Writing& with);

}  // namespace cb::decompile::catches
