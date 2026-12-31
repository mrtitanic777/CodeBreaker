// The instructions of _asm made machine code, with the encodings Microsoft's compilers choose.
#pragma once

#include <cstdint>
#include <vector>

#include "build/front/tree.hpp"
#include "build/front/unit.hpp"

namespace cb::build::front {

struct CallRules;       // (call_rules.hpp)

struct AssembledCode {
    struct Patch {
        enum class Kind : std::uint8_t {
            Address,        // of `declaration` (16 bits: in its segment)
            Segment,        // 16 bits: that segment
            FarPointer,     // 16 bits: both, 4 bytes
            Emulator,       // 16 bits: no bytes; an instruction of the 8087 begins here. `plus`: 0; 1 for a wait alone; 8 to 11 for the segment ES to DS
            Import,         // ... of the pointer to it that another module gives
            Local,          // how far `declaration` is from EBP (BP)
            Relative,       // from behind these bytes to `declaration`
            Label,          // ... to `label`, which stands elsewhere in the function
        };
        std::size_t at = 0;             // 4 bytes; with 16 bits 2; `size` says when it is 1
        int size = 0;                   // 1: of a jump that has no longer form (loop, jecxz)
        int modrm = 0;                  // 32 bits, a Local: how many bytes before `at` its ModRM byte stands: one byte may do for it
        bool shortens = false;          // 32 bits, a Label: the jump may be made a short one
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
    std::uint8_t writes = 0;            // the general registers that may have changed, a bit for each number (BX is 3, SI is 6, DI is 7)
};

// `short_jumps`: a jump whose target is near enough takes one byte for it (as with /O; a jump to a label outside these lines never does).
// What is wrong is said among the unit's diagnostics, and that instruction is left out.
AssembledCode assemble(Unit& unit, const std::vector<const AssemblyLine*>& lines, bool short_jumps);
// What a `#pragma aux` has done in the place of a call. Throws NotTaken when a line of it is not understood.
AssembledCode code_of_rules(Unit& unit, const CallRules& rules);

}  // namespace cb::build::front
