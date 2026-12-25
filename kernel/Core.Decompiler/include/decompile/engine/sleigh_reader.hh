// decompile/engine/sleigh_reader.hh -- the decompiler core's SLEIGH translator as CodeBreaker's one instruction reader.
//
// A processor is a SLEIGH description (languages/<cpu>.sla, compiled from languages/src/<cpu>/*.slaspec by sleigh.exe); the same
// description the decompiler lifts to p-code reads the instructions here. Nothing of the core shows through this header.
//
//     sleigh::Reader z80(languages / "z80.sla", {});
//     for (const sleigh::Instruction& i : z80.read(bytes.data(), bytes.size(), 0x0000, 16)) ...    // "LD A,0x12"
//     sleigh::Lifted l = xenon.pcode(bytes.data(), bytes.size(), base, address);                    // its p-code, as data
#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace cb::decompile::sleigh {

// How control leaves an instruction, as its p-code says: the last branch, call or return it holds. A branch inside the instruction
// (to a p-code label: a conditional RET's test, a REP's loop) is not a way out of it, so a conditional return falls through (Next).
enum class Flow {
    Next,      // falls through
    Branch,    // may go to `target` or fall through
    Jump,      // goes to `target` only
    Call,      // calls `target` (or through a register: CallIndirect), then falls through
    CallIndirect,
    Return,
    Indirect,  // goes through a register or memory cell
};

struct Instruction {
    std::uint64_t address = 0;
    std::size_t length = 0;     // 0: the bytes there are no instruction of the processor's
    std::string mnemonic;
    std::string operands;
    Flow flow = Flow::Next;
    std::optional<std::uint64_t> target;   // where a branch, jump or call goes, when it is a constant address
};

// ---- p-code: what an instruction does, as the description says it (the recompiler writes each operation as C++) ----------------

// The operations, numbered as the core numbers them (sleigh_reader.cc checks that they agree).
enum class Op : unsigned {
    Copy = 1, Load, Store, Branch, CBranch, BranchInd, Call, CallInd, CallOther, Return,
    IntEqual, IntNotEqual, IntSLess, IntSLessEqual, IntLess, IntLessEqual, IntZext, IntSext, IntAdd, IntSub, IntCarry, IntSCarry,
    IntSBorrow, Int2Comp, IntNegate, IntXor, IntAnd, IntOr, IntLeft, IntRight, IntSRight, IntMult, IntDiv, IntSDiv, IntRem, IntSRem,
    BoolNegate, BoolXor, BoolAnd, BoolOr,
    FloatEqual, FloatNotEqual, FloatLess, FloatLessEqual, FloatNan = 46, FloatAdd, FloatDiv, FloatMult, FloatSub, FloatNeg, FloatAbs,
    FloatSqrt, FloatInt2Float, FloatFloat2Float, FloatTrunc, FloatCeil, FloatFloor, FloatRound,
    Piece = 62, Subpiece, Insert = 70, ZPull, PopCount, LzCount, SPull,
};
// The operation's name as the core prints it ("INT_ADD", "CALLOTHER" ...).
const char* op_name(Op op);

// Where a varnode is. `Constant`: the offset is the value (a branch's target inside the instruction is a Constant too: the number of
// operations to move by, signed). `Memory`: a processor space (ram); `space` says which, by its index among the description's spaces.
enum class Space : std::uint8_t { Constant, Register, Unique, Memory };

struct Varnode {
    Space kind = Space::Constant;
    std::uint64_t offset = 0;   // in bytes (a register's place in the register space, a temporary's number, an address)
    unsigned size = 0;          // bytes
    unsigned space = 0;         // Memory: the space's index (space_name() names it)
    bool operator==(const Varnode& o) const { return kind == o.kind && offset == o.offset && size == o.size && space == o.space; }
    bool operator!=(const Varnode& o) const { return !(*this == o); }
};

// One operation. LOAD and STORE take the space as their first input (a Constant whose offset is the space's index), then the address
// (and STORE the value). CALLOTHER's first input is the user operation's number (user_op_name() names it). Branches and calls name
// their target as a Memory varnode (an address of the code space) or, inside the instruction, as a Constant.
struct PcodeOp {
    Op op = Op::Copy;
    std::optional<Varnode> output;
    std::vector<Varnode> inputs;
};

// One instruction's p-code: its length in bytes (0: no instruction of the processor's) and its operations in order.
struct Lifted {
    std::uint64_t address = 0;
    std::size_t length = 0;
    std::vector<PcodeOp> ops;
};

// ---- detail: an instruction's operands, the registers it reads and writes, and where its constants sit in its bytes -------------------
// What a disassembler's "detail mode" gives, read from the same parse the text and the p-code come from: any description, any processor.
enum class OperandKind : std::uint8_t { Register, Immediate, Memory };

// A memory operand's parts, as the description prints them ("dword ptr FS:[EBX + ESI*0x4 + 0x10]" is FS, EBX, ESI, 4, 0x10). Empty when
// absent. An address the description prints as one number (x86-64's RIP-relative [0x140001000], an absolute [0x1234]) is a displacement
// with no base.
struct MemoryParts {
    std::string segment;   // a segment the operand names ("FS"); empty when it names none
    std::string base;
    std::string index;
    unsigned scale = 1;
    std::int64_t displacement = 0;
};

struct Operand {
    OperandKind kind = OperandKind::Immediate;
    std::string text;               // as printed: "EAX", "0x10", "dword ptr [EBX + 0x8]"
    unsigned size = 0;              // bytes: the register's, the immediate's, the memory the operand reads or writes (0: not said)
    std::string reg;                // Register: its name
    Varnode at;                     // Register: its place
    std::uint64_t value = 0;        // Immediate: in `size` bytes, zero-extended (a branch's or call's target: its address)
    MemoryParts memory;             // Memory
    bool read = false;              // Register: the p-code reads it before writing it; Memory: the instruction loads
    bool written = false;           // Register: the p-code writes it; Memory: the instruction stores
};

// A constant of the encoding: where it sits in the instruction's bytes and whether it is part of an address (a displacement) or a value
// of its own (an immediate, a branch's offset). Only whole bytes count (x86's ModRM fields are not constants). A displacement the
// description matches without showing it (x86's [EAX] encoded as mod 01 with a zero byte, for a relocation) is a field of value 0.
struct Field {
    unsigned offset = 0;     // bytes from the start of the instruction
    unsigned size = 0;       // bytes
    std::int64_t value = 0;  // as the field holds it (signed for a signed field)
    bool address = false;
};

struct RegisterUse {
    std::string name;        // the description's name ("EAX", "CF", "r3")
    Varnode at;
};

struct Detail {
    Instruction instruction;            // length 0: no instruction there (the rest is empty)
    std::vector<Operand> operands;      // in printed order: the parts of the operand text between its top-level commas
    std::vector<RegisterUse> reads;     // registers the p-code reads before it writes them (x86's flags are registers: CF, ZF ...)
    std::vector<RegisterUse> writes;    // registers it writes
    std::vector<Field> fields;          // in byte order
    // The first displacement and the first immediate, as x86 disassemblers report them (Capstone's disp_offset and imm_offset); nullptr
    // when the instruction has none.
    const Field* displacement() const {
        for (const Field& f : fields) if (f.address) return &f;
        return nullptr;
    }
    const Field* immediate() const {
        for (const Field& f : fields) if (!f.address) return &f;
        return nullptr;
    }
};

class Reader {
public:
    // `sla`: a compiled description; `context`: the description's context variables to start from (x86's "addrsize", ARM's
    // "TMode" ...). Error (std::runtime_error) for a file that is not a description.
    Reader(const std::filesystem::path& sla, const std::vector<std::pair<std::string, int>>& context);
    ~Reader();
    Reader(const Reader&) = delete;
    Reader& operator=(const Reader&) = delete;

    // `count` instructions (0: all) of the `size` bytes at `code`, the first at `base`. A place that does not decode is one
    // Instruction of length 0; the caller decides how far to step over it.
    std::vector<Instruction> read(const std::uint8_t* code, std::size_t size, std::uint64_t base, std::size_t count) const;
    // The same with context variables set over the whole of the bytes read (the 65816's register widths `m16` and `x16`): what an
    // earlier read left in the translator's context at these addresses (a REP's or SEP's change for the instructions after it) is
    // replaced, so the instruction is read in the context given, whatever was read before.
    std::vector<Instruction> read(const std::uint8_t* code, std::size_t size, std::uint64_t base, std::size_t count,
                                  const std::vector<std::pair<std::string, int>>& context) const;
    // The one instruction at `address` of the `size` bytes at `code` (the first at `base`), as read() reads it. Reading again in
    // the same bytes keeps the translator's parses (a decoder following code calls this for every instruction of one image).
    // `part`: how much of it to read -- All (length, text, flow and target), Text (no flow: the p-code is not made), Length (the
    // length alone: a sweep that only steps from instruction to instruction).
    enum class Part { All, Text, Length };
    Instruction at(const std::uint8_t* code, std::size_t size, std::uint64_t base, std::uint64_t address, Part part = Part::All) const;
    // The same into `ins`, whose strings' memory is used again: for a caller that reads instruction after instruction.
    void at(const std::uint8_t* code, std::size_t size, std::uint64_t base, std::uint64_t address, Instruction& ins, Part part = Part::All) const;
    // at() keeps what it read of an instruction whose text and flow do not depend on where it is, by its bytes and context, and
    // answers the same bytes again from that (most of real code: 72% of the instructions of three Windows DLLs repeat bytes read
    // before). drop_kept() forgets it all: a benchmark that measures reading, not remembering, drops it between passes.
    void drop_kept() const;
    // at() reads from the description's tables (sleigh_compiled.hh) and asks the runtime for what they do not know. Off, the runtime
    // reads everything: the reference the tables are checked against (x86prof check, the engine's tests).
    void use_tables(bool use) const;
    // How many instructions at() asked the runtime for since the reader was made: what the tables did not know.
    std::size_t asked_runtime() const;
    // The smallest step the processor's instructions take (its alignment), in bytes.
    std::size_t alignment() const;
    // Whether what an instruction sets in the context for the instructions after it (ARM's BLX switching the target to Thumb, a
    // 65816's REP) is kept: on by default (a decoder following code wants it); off, each instruction is read in the context the reader
    // started in, as a disassembler reading one instruction at a time (Capstone) reads it.
    void keep_context_changes(bool keep);

    // The p-code of the one instruction at `address` of the `size` bytes at `code` (the first at `base`), as the decompiler and the
    // emulator get it from the description. A place that does not decode (or runs past the bytes) is a Lifted of length 0, no ops.
    Lifted pcode(const std::uint8_t* code, std::size_t size, std::uint64_t base, std::uint64_t address) const;
    // The one instruction at `address` with its detail: operands, registers read and written, its constants' places in the bytes.
    Detail detail(const std::uint8_t* code, std::size_t size, std::uint64_t base, std::uint64_t address) const;
    // How many details were read from the parse and p-code since the reader was made; the others came from those of the same
    // instruction with other numbers in it (sleigh_detail.hh).
    std::size_t details_read() const;
    // The description's name of the register that holds `size` bytes at `offset` of the register space ("r3", "cr0", "vs32"), or empty
    // when none does. A part of a bigger register is named by it (the low word of r3, 4 bytes at r3's offset + 4, is "r3"): compare
    // with register_named() to tell the part.
    std::string register_name(std::uint64_t offset, unsigned size) const;
    // A register's place by its name: nullopt when the description has no such register.
    std::optional<Varnode> register_named(const std::string& name) const;
    // A user operation's name by its number (CALLOTHER's first input); empty for a number the description has none for.
    std::string user_op_name(std::uint64_t index) const;
    // A space's name by its index (a Memory varnode's `space`, LOAD's and STORE's first input).
    std::string space_name(unsigned index) const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace cb::decompile::sleigh
