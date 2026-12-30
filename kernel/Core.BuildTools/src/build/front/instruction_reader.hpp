// One instruction of the 8086 up to the Pentium, of the coprocessor too, read from its bytes: for the listings.
#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace cb::build::front {

struct Instruction {
    struct Operand {
        enum class Kind : std::uint8_t {
            Register,           // `name`
            Memory,
            Number,
            Target,             // of a jump or call: `number` is its place in the code
            FarPointer,         // `number`: the offset; `segment`
        };
        Kind kind = Kind::Register;
        std::string_view name;
        int size = 0;                       // Memory: how many bytes; 0: not said (lea, lgdt)
        std::string_view base, index;       // Memory: registers; empty: none
        int scale = 1;
        std::string_view segment_register;  // Memory: written before it (es:)
        std::int64_t number = 0;            // a number is what it means: with its sign when it was made longer
        unsigned segment = 0;
        int at = -1;                        // where its number or displacement stands in the instruction; -1: it has none
        int width = 0;                      // ... and in how many bytes
    };
    enum class Flow : std::uint8_t { Next, Branch, Jump, Call, Return };

    int length = 0;                         // 0: these bytes are none
    std::vector<std::string_view> prefixes; // lock, rep, repnz
    std::string_view name;
    std::vector<Operand> operands;
    Flow flow = Flow::Next;
    bool is_short = false;                  // a jump with a distance of one byte
    bool is_far = false;                    // a call, jump or return
    bool waits = false;                     // an instruction of the coprocessor with FWAIT in front, as one
};

// The one at `at` of `code`. With `takes_waits`, FWAIT belongs to the coprocessor's instruction behind it.
Instruction read_instruction(std::span<const std::uint8_t> code, std::size_t at, bool is_32, bool takes_waits);

}  // namespace cb::build::front
