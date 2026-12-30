// build/calls_compared.hpp -- what a function of a rebuilt 16-bit module calls, against what the original's calls, read from the instructions of both.
//
// The check runs a function on inputs, and code that no input reached is not seen by it, whether it is there or not. This reads all of a function: a
// compiler that leaves out a part of one (SETUPX's sub_25_0838, a loop entered by a goto) takes the calls in it along.
#pragma once

#include <map>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "core/core16_types.hpp"
#include "formats/ne.hpp"

namespace cb::build::calls_compared {

// A function at its place in both images. All of a module's are given: calls are told by their names, and one ends where the next begins.
struct Function {
    std::string name;
    core16::SegOff original, ours;
    bool is_compared = false;   // (it was compiled from C: the others are the original's instructions)
};

struct Finding {
    enum class Kind {
        NoWayOut,    // instructions of ours from which neither a return nor a call is ever reached, and the original has none such
        LostCall,    // the original calls it, ours never
        LostOrder,   // in the original this call can come directly after that one, or first, or last: in ours it cannot
    };
    std::string function;
    Kind kind = Kind::NoWayOut;
    std::string what;
};

struct Compared {
    std::size_t functions = 0;       // that were compared
    std::string error;               // why none was
    std::vector<Finding> findings;
    std::vector<std::string> not_followed;   // functions with a jump through a table or a pointer that is not understood, on either side: not compared
};

// Equal ends joined, or written out twice, change how often a call is written and not what can follow what. So the orders are compared, and the number of
// calls is not. An order the original's jumps never allow, by what the function itself put in its registers and its locals, does not count:
// `for (i = 0; i < 5; i++) f();` tests i before the first call, and a compiler that knows the result leaves the test out.
Compared compare(const formats::ne::Module& original, const formats::ne::Module& ours, std::span<const Function> functions);

// "sub_25_0838: never calls KERNEL.88"
std::string text_of(const Finding& finding);

// Where a linker's map (WLINK's) has each symbol of the image.
std::map<std::string, core16::SegOff> places_in_map(std::string_view map_text);

// What a build's report says of it; nothing when nothing was found.
std::vector<std::string> report_lines(const Compared& compared);

}  // namespace cb::build::calls_compared
