// decompile/engine/sleigh_compiled.hh -- a loaded SLEIGH description as flat tables, and the fast reading of one instruction from them.
//
// The runtime (core/cpp) reads an instruction by walking objects: a tree of constructor states, virtual calls for each value and
// name, a stream for the text, and for a branch all of its p-code. Compiled holds the same description as arrays -- the decisions,
// the patterns, each constructor's operands, context changes, text and way out -- and reads from those with no allocation.
// Most instructions of a program are ones read before with other numbers in them, so a reading is kept as a shape: the bytes that
// decided it (its opcode, its register fields), its text with a gap for each number, and how each number is made of the other bytes
// and the address. The next instruction with the same deciding bytes is that shape with its own numbers put in.
// What it does not know for certain (a delay slot, a change of the context after the instruction, an instruction longer than the
// bytes loaded) it says it does not know, and the caller asks the runtime, which stays the reference.
#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>

namespace ghidra {
class Sleigh;
}

namespace cb::decompile::sleigh {

class Compiled {
public:
    static constexpr std::size_t kBytes = 16;      // the bytes a reading looks at (the runtime's MAX_INSTRUCTION_LEN)
    static constexpr std::size_t kBuffer = 40;     // the bytes `code` must hold (what follows the instruction, or zeros)
    static constexpr std::size_t kText = 512;

    enum class Answer : std::uint8_t { Read, NoInstruction, Unknown };   // Unknown: ask the runtime
    // The way out, numbered as sleigh_reader.hh's Flow.
    struct Result {
        std::uint32_t length = 0;
        std::uint32_t mnemonic = 0, operands = 0;   // lengths: the mnemonic is text[0, mnemonic), the operands follow it
        std::uint8_t flow = 0;
        bool has_target = false;
        std::uint64_t target = 0;
        std::uint32_t shape = 0;   // the shape it was read from (0: none, or one made just now)
        char text[kText];
    };
    enum class Part : std::uint8_t { Length, Text, All };

    // `context_words`: how many words the context is, as read() is given it. The tables are made once for all
    // who use them at the time, in every process.
    Compiled(const ghidra::Sleigh& description, std::size_t context_words);
    ~Compiled();
    Compiled(const Compiled&) = delete;
    Compiled& operator=(const Compiled&) = delete;

    // Whether the tables of this description are made already (by this process or another; making them takes as long as reading
    // 100,000 to 200,000 instructions without).
    static bool made(const ghidra::Sleigh& description, std::size_t context_words);

    // Whether any reading can be answered from the tables (not a description of a word-addressed processor).
    bool usable() const;
    // The instruction whose bytes `code` begins with (kBuffer bytes), at `address`, in the context words given.
    // (it keeps shapes: one caller at a time)
    Answer read(const std::uint8_t* code, const std::uint32_t* context, std::uint64_t address, Part part, Result& out);
    void forget_shapes();
    // Counts the times the shapes were forgotten: a shape's number means another one after that.
    std::uint32_t generation() const;

private:
    struct Tables;
    struct Shapes;
    Answer parse(const std::uint8_t* code, const std::uint32_t* context, std::uint64_t address, Part part, Result& out, bool keep);
    template <class R>
    Answer parse(R& reading, const std::uint32_t* context, Part part, Result& out) const;
    struct Known;
    std::shared_ptr<const Tables> t_;
    std::unique_ptr<Shapes> s_;
};

}  // namespace cb::decompile::sleigh
