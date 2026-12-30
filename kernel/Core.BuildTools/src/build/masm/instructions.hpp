// One instruction to its bytes, by Core.Assembler's encoder. Names become numbers of its own ("targets"), and what it writes in their place is told
// back as references, so that the object file can have its fixups.
#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "toolchain/x86asm/types.hpp"

namespace cb::build::own_masm {

class InstructionEncoder {
public:
    struct Reference {
        std::uint32_t at = 0;               // in the instruction
        std::uint32_t size = 0;
        int target = 0;
    };
    struct Encoded {
        std::vector<std::uint8_t> bytes;
        std::vector<Reference> references;
        std::vector<Reference> numbers;     // distances and values, those of the references among them
        std::string refusal;                // why there is none; else empty
    };

    InstructionEncoder();
    ~InstructionEncoder();
    InstructionEncoder(const InstructionEncoder&) = delete;
    InstructionEncoder& operator=(const InstructionEncoder&) = delete;

    void set_processor(int level, bool is_privileged);  // 0: 8086 ... 6
    void set_width(bool is_32);
    void set_waits(bool on) { waits_ = on; }            // the 8087 is told to be waited for
    bool waits() const { return waits_; }

    Encoded encode(x86asm::Insn instruction);
    std::vector<std::uint8_t> real(std::string_view text, bool is_negative, std::uint32_t size);
    // `size` bytes that do nothing, as ALIGN writes them.
    void fill(std::uint32_t size, const std::function<void(std::span<const std::uint8_t>)>& put) const;

private:
    struct State;
    std::unique_ptr<State> state_;
    bool is_32_ = false, waits_ = true;
};

}  // namespace cb::build::own_masm
