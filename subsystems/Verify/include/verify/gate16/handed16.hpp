// verify/gate16/handed16.hpp -- what the calls of a 16-bit function are handed the address of: the bytes it stored there itself.
//
//     const FrameUse use = frame_use(code);   // (the function's own bytes, once for each side)
//     auto theirs = handed_records(original_trace, original_use, data_length), mine = handed_records(rebuilt_trace, rebuilt_use, data_length);
//     if (auto d = handed_difference(theirs, original_names, mine, rebuilt_names, calls, {})) ... d->second says which byte
//
// An argument that is a place in the stack says nothing of itself: two builds lay out their frames differently. What the function put there for the callee does.
// A byte that differs is asked about once more: the original is run over other bytes in its frame, and what then differs from itself goes into `unsaid`.
// Both checks of 16-bit functions use this: each function on its own (gate16/isolated16) and the lane (lanes/win16).
#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include "core/bytes.hpp"
#include "emulate/windows16.hpp"
#include "verify/lanes/win16.hpp"

namespace cb::verify::gate16 {

// What a function's instructions say of its frame, by the distance from BP: the places whose address it takes, and the bytes it reads itself.
struct FrameUse {
    std::set<int> taken, read;
};
FrameUse frame_use(ByteView code);

// What a call is handed the address of: the bytes the function itself stored there before the call, by their distance from the address.
struct HandedRecord {
    std::size_t call = 0, argument = 0;   // (its place among the calls in the order they were made, callees and imports together, and the word's among its arguments)
    std::string name;
    int border = 0;                       // how far it can reach: to the next place whose address is taken, or to BP
    std::map<int, std::uint8_t> stored;
    std::set<int> meant;                  // of those, the ones that are there for the callee
};
// (`data_length`: how long the data segment is that both sides have alike)
std::vector<HandedRecord> handed_records(const emulate::windows16::Trace16& trace, const FrameUse& use, std::size_t data_length);

using HandedByte = std::tuple<std::size_t, std::size_t, int>;   // (a call, its argument, the distance from the address it holds)

// The first byte of a record the two hand on that is another in ours, but those in `unsaid`, and what the verdict says of it. Only the first `calls` calls, which
// both made, are asked about. The names: which of the module's functions a far pointer names, on each side.
std::optional<std::pair<HandedByte, std::string>> handed_difference(const std::vector<HandedRecord>& original, const lanes::PointerName& name_orig,
                                                                    const std::vector<HandedRecord>& ours, const lanes::PointerName& name_ours, std::size_t calls,
                                                                    const std::set<HandedByte>& unsaid);

// Adds the bytes that say nothing: those the original, run `again` over other bytes in its frame, hands on as others. `same_call`: whether that run made this call as before.
void add_unsaid(std::set<HandedByte>& unsaid, const std::vector<HandedRecord>& original, const std::vector<HandedRecord>& again, const std::function<bool(std::size_t)>& same_call);

}  // namespace cb::verify::gate16
