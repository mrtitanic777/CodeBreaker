// Names that are no place in the program but one in memory: a number, and perhaps the paragraph that it is counted from (PUBDEF without a segment). The
// linker writes them itself, for they stay the same wherever the program is loaded.
#pragma once

#include <cstddef>
#include <cstdint>

#include "build/link/object_module.hpp"
#include "core/bytes.hpp"

namespace cb::build::linking {

struct FixedName {
    std::uint32_t offset = 0;               // with what the fixup adds to it
    std::uint16_t paragraph = 0;
};

// Writes what the fixup `f` asks for to `at`. LINK 5.60 knows the number alone: the place of a selector or a far address stays as the object has it, and
// a far call becomes a breakpoint.
void put_fixed_name(Bytes& bytes, std::size_t at, const Fixup& f, const FixedName& name, bool is_like_link, bool is_code);

}  // namespace cb::build::linking
