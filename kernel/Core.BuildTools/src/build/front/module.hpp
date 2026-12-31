// A translation unit that was read made an object file: its functions through a code generator, its data, and the names of both.
#pragma once

#include <functional>
#include <string>
#include <vector>

#include "build/codegen16/codegen16.hpp"
#include "build/codegen32/whole.hpp"
#include "build/front/listing_notes.hpp"
#include "build/front/object_file.hpp"
#include "build/front/unit.hpp"

namespace cb::build::front {

struct ModuleOptions {
    std::string source;                     // the source file's name, as it was given
    std::string code_segment;               // /NT; empty: _TEXT, or NAME_TEXT where each module has its own
    std::string code_class = "CODE";        // /NC, no switch of Microsoft's: the class of 16-bit segments of code
    std::string frame_helper;               // /NH, no switch of Microsoft's: the routine that makes every function's frame (codegen16/helper_frame.hpp)
    bool line_numbers = false;              // /Zd
    bool symbols = false;                   // /Z7, /Zi: names, types and places for a debugger
    std::string object;                     // the object file's name, which stands among them
    ListingNotes* notes = nullptr;          // /Fa and its like: filled with what a listing needs; the object file is the same with and without
    std::vector<std::string> libraries;     // the ones the program is linked with when nothing else is said
};

struct Generators {
    // build/codegen16's or build/codegen32's `generate`.
    std::function<codegen16::Result(codegen16::Function&)> optimizing;
    // 32 bits: the one that takes every function, for what the other refuses, /Od and __try.
    std::function<codegen32::whole::Result(codegen32::whole::Function&)> whole;
    // Whether that one is the better of the two: codegen32::whole::is_better_in_loops.
    std::function<bool(codegen32::whole::Function&)> is_whole_better = {};
};

// What cannot be made is said among the unit's diagnostics.
ObjectFile make_module(Unit& unit, const ModuleOptions& options, const Generators& generators);

}  // namespace cb::build::front
