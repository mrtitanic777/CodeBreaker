// The second half of the 16-bit RC: the resources of a .res file go into a finished program for Windows (an NE file), whose segments are sorted for
// fast loading and whose header is marked.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "core/bytes.hpp"

namespace cb::build::rc {

struct Binding {
    bool keeps_order = false;           // -k: the segments are not sorted for fast loading
    std::uint16_t marks = 0;            // of the header: -t, -l, -m, -e, -p
    std::uint16_t version = 0x30A;      // of Windows: -31, or 300h for -30
};

namespace mark {
inline constexpr std::uint16_t kProtectedOnly = 0x8, kUsesEms = 0x10, kMultipleInstance = 0x20, kEmsDriver = 0x40, kPrivateLibrary = 0x4000, kAll = 0x4078;
}

struct Bound {
    std::optional<Bytes> program;       // nothing when there is a fault
    std::string fault;
    bool is_no_program = false;         // the fault: it is no program for Windows of 16 bits
    // A line of what was done; warnings are said without -v too.
    struct Line {
        std::string text;
        bool is_warning = false;
    };
    std::vector<Line> said;
};

// The program with the resources of `res` in place of those it had. An empty `res`: it has none.
Bound put_in(ByteView program, ByteView res, const Binding& how);

}  // namespace cb::build::rc
