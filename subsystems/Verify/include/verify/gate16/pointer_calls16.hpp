// verify/gate16/pointer_calls16.hpp -- what a 16-bit function hands the functions it calls through a pointer.
//
//     const PointerCalls sites(function_code(segment, from, end, true), called_at);   // (the function's own instructions, once for each side)
//     options.watched = sites.places();                                               // the run then tells the stack at each of them (Trace16::pointer_calls)
//     for (const auto& c : trace.pointer_calls) if (auto n = sites.words(c)) ...      // the first *n of c.words are the arguments
//
// Such a callee is not known, nor how many bytes it takes off: a run answers it with nothing, or with what the function called happens to take, and a call with
// too few arguments looked like one with all of them. But the function goes on after the call, and there its stack has to be where it began the statement. So
// from where SP was at the call, and what the instructions after it still take off down to the frame's end, follows what the callee must have taken. Words
// pushed for a call around this one, and registers put away around it, are taken off later and so are not its arguments.
// Where the instructions do not tell, nothing is compared, and a function that passes is told as not wholly checked (Isolated16Answer::ran).
#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "decompile/describe.hpp"
#include "emulate/windows16.hpp"

namespace cb::verify::gate16 {

// A call instruction whose callee is known: the words it takes off the stack (absent: not known), or that it is the stack probe, which makes room.
struct CalledAt {
    std::optional<std::uint32_t> removes;
    bool makes_room = false;
};

// Which instructions of `body` the function comes to from its start; `cases`: the places its tables send to. What lies between its last return and the next name can
// be another function's.
std::vector<bool> reached(const std::vector<decompile::describe::Insn>& body, const std::set<std::int64_t>& cases);

class PointerCalls {
public:
    PointerCalls() = default;
    PointerCalls(const std::vector<decompile::describe::Insn>& body, const std::function<CalledAt(const decompile::describe::Insn&)>& called, const std::set<std::int64_t>& cases = {});
    // Where the function calls through a pointer.
    std::set<std::uint32_t> places() const;
    // How many words this call hands its callee.
    std::optional<std::size_t> words(const emulate::windows16::PointerCall& call) const;

private:
    struct Site {
        std::uint32_t left = 0;      // the words between SP after the call and the frame's BP, or the return address
        std::uint32_t cleaned = 0;   // those of them that are the call's arguments, taken off by the function itself
        bool known = false;
        bool half = false;           // `push cs` before a near call: the return address's, no argument
    };
    std::map<std::uint32_t, Site> sites_;
    bool framed_ = false;
};

// A call through a pointer, for the comparison: how many calls were made before it, its arguments as what they are (absent: how many is not known), and where it stands.
struct PointedCall {
    std::size_t calls_before = 0;
    std::optional<std::vector<std::string>> words;
    std::uint32_t at = 0;
};
using PointedWord = std::pair<std::size_t, std::size_t>;   // (a call through a pointer, one of its words)

// What the verdict says of the first call through a pointer that is handed another number of words in ours, or another word that is not in `unsaid`.
std::optional<std::string> pointed_difference(const std::vector<PointedCall>& original, const std::vector<PointedCall>& ours, const std::set<PointedWord>& unsaid);

// The original's calls through a pointer whose arguments the two could be compared by, by where they stand.
std::set<std::uint32_t> pointed_compared(const std::vector<PointedCall>& original, const std::vector<PointedCall>& ours);

// Adds the words that say nothing: those the original, run `again` over other bytes in its frame, hands on as others.
void add_unsaid(std::set<PointedWord>& unsaid, const std::vector<PointedCall>& original, const std::vector<PointedCall>& again);

}  // namespace cb::verify::gate16
