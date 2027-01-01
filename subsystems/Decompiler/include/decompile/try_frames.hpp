// decompile/try_frames.hpp -- Microsoft's `__try { } __except { }` and `__try { } __finally { }` in 32-bit x86 code, shown to the decompiler.
//
// The compiler keeps the number of the `__try` a function is in at [ebp - 4], and says in a table, for each, the one around it, its filter and its
// handler. Nothing in the code goes to a handler: the system does. Read as written, a handler is code that nothing reaches, and the frame is noise.
// So the decompiler is given other bytes for such a function (`bytes` lines before the module's own): the frame's instructions are NOPs, and each store
// of a number is a jump to a marker in memory of its own, which stores to a cell and, where a `__try` begins, may go on at its handler, by way of the
// filter's code where it has any. A local that the handler uses and that the `__try` changes is given to a function of no name in the original, kKeeps, at the
// end of the `__try` and on the way to the handler: the C then has it in memory, where the one leaves it for the other. The C has
// the cells' names where a `__try` begins and ends, and written() puts the words there.
//
// A `__finally` is a piece of code with a `ret` of its own that its function calls at the end of the `__try`, and that the system calls where the `__try` is left
// by an exception. It is shown as a copy in the markers' memory, which both ways go to and which goes on behind the call, with a marker at its end.
#pragma once

#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "decompile/describe.hpp"
#include "formats/pe.hpp"

namespace cb::decompile::tries {

using describe::Va;

inline constexpr std::string_view kKeeps = "codebreaker_try_keeps";

struct Marker {
    bool enters = false;    // a `__try` begins here; else one ends
    int level = 0;          // its number in the function's table
    Va cell = 0;            // stored to where it ends; the next word is asked, where it begins, whether the handler runs
    bool filters = false;   // its filter has code, which comes before the handler: it reads what it is told of the exception at `cell`, and its answer is
                            // stored in the word behind the one that is asked
    bool done = false;      // the end of its `__finally`
    bool unwinds = false;   // one ends because the code leaves it in the middle (`return` in a `__try` with a `__finally`): the runtime is asked to do the `__finally`
};

struct Frame {
    std::vector<Marker> markers;
    std::vector<int> enclosing;   // for each `__try`, the number of the one around it, -1 for none
    std::set<Va> finals;          // where the code of each `__finally` begins: part of the function, though a call goes there
};

struct Shown {
    std::map<Va, Frame> frames;           // by function
    std::map<Va, std::string> refused;    // the functions with a frame that is left as it is, and why
    std::vector<std::string> lines;       // the description's `bytes` lines, to come before the module's own
};

// The functions of `functions` whose frames can be shown so; the bytes are written to a file in `outdir`.
Shown show(const formats::pe::Image& image, std::span<const Va> functions, const std::filesystem::path& outdir);

// Where the filters and handlers of a function's frame begin: places inside it, though nothing in it goes there and a search for functions takes each for one.
std::set<Va> inside(const formats::pe::Image& image, Va function);

// A function's C with its markers written as `__try` and `__except`; nullopt when they are not where that can be said,
// and `why` (when given) what is in the way.
std::optional<std::string> written(std::string_view text, const Frame& frame, std::string* why = nullptr);

}  // namespace cb::decompile::tries
