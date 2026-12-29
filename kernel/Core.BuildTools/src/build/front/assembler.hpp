// The instructions of _asm made machine code (32 bits), with the encodings Microsoft's compilers choose.
#pragma once

#include <cstdint>
#include <vector>

#include "build/front/tree.hpp"
#include "build/front/unit.hpp"

namespace cb::build::front {

struct AssembledCode {
    struct Patch {
        enum class Kind : std::uint8_t {
            Address,        // of `declaration`
            Import,         // ... of the pointer to it that another module gives
            Local,          // how far `declaration` is from EBP
            Relative,       // from behind these 4 bytes to `declaration`
            Label,          // ... to `label`, which stands elsewhere in the function
        };
        std::size_t at = 0;             // 4 bytes
        Kind kind = Kind::Address;
        const ValueDeclaration* declaration = nullptr;
        const LabelDeclaration* label = nullptr;
        std::int32_t plus = 0;
    };
    struct Label {
        std::size_t at = 0;
        const LabelDeclaration* label = nullptr;
    };
    std::vector<std::uint8_t> bytes;
    std::vector<Patch> patches;
    std::vector<Label> labels;          // in order
};

// `short_jumps`: a jump whose target is near enough takes one byte for it (as with /O; a jump to a label outside these lines never does).
// What is wrong is said among the unit's diagnostics, and that instruction is left out.
AssembledCode assemble(Unit& unit, const std::vector<const AssemblyLine*>& lines, bool short_jumps);

}  // namespace cb::build::front
