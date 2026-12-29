// The instructions CodeBreaker's own 16-bit code generator works with, and their bytes. Registers below kFirstVirtual are the processor's,
// the others wait to be given one (allocate.hpp).
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "build/codegen16/codegen16.hpp"
#include "build/codegen16/tree.hpp"

namespace cb::build::codegen16 {

using Reg = std::uint16_t;
inline constexpr Reg AX = 0, CX = 1, DX = 2, BX = 3, SP = 4, BP = 5, SI = 6, DI = 7, ES = 8, CS = 9, SS = 10, DS = 11;
inline constexpr Reg FLAGS = 12;   // the arithmetic flags, as something read and written
inline constexpr Reg kFirstVirtual = 16;
inline constexpr Reg kNoReg = 0xFFFF;
constexpr bool is_virtual(Reg r) { return r >= kFirstVirtual && r != kNoReg; }
constexpr bool is_segment(Reg r) { return r >= ES && r <= DS; }

// A set of the processor's registers, a bit for each.
using RegSet = std::uint16_t;
constexpr RegSet bit(Reg r) { return static_cast<RegSet>(1u << r); }
inline constexpr RegSet kBytes = bit(AX) | bit(CX) | bit(DX) | bit(BX);
inline constexpr RegSet kWords = kBytes | bit(SI) | bit(DI);
inline constexpr RegSet kPointers = bit(BX) | bit(SI) | bit(DI);
inline constexpr RegSet kLostInCall = kBytes | bit(ES);

enum class Mop : std::uint8_t {
    Mov, Add, Or, Adc, Sbb, And, Sub, Xor, Cmp,   // (Add ... Cmp in the processor's own order)
    Test, Inc, Dec, Neg, Not, Mul, Imul, Div, Idiv, ImulBy,   // ImulBy: a = b * c
    Shl, Shr, Sar, Rcl, Rcr,
    Rol, Ror,         // (they say nothing of the result being 0)
    Cbw, Cwd,
    Movsx, Cdq,       // of the 80386: a word made 4 bytes, and EAX made 8
    Cmc, Push, Pop, Lea, Les, Xchg,
    Call,             // of a symbol: `far`, or near; `push_cs` before a near one of a far function
    CallThrough,      // of the address in the memory a
    Jump, JumpIf, JumpTable,   // JumpTable: jmp cs:[a+table], the table (`targets`) after it
    Label, Return,
    Enter, Leave,
    Movs, RepMovs,    // `size` bytes from DS:SI to ES:DI, once or CX times; SI and DI move past them
    Stos, RepStos,    // AL or AX to ES:DI, once or CX times; DI moves past them
    RepneScas,        // AL is looked for from ES:DI on, in at most CX bytes; DI moves past the one found
    Lds,
    InPlace,          // one of the library's functions (`library`): all it takes is in the registers (library_reads), and no instruction may come between its own
    X87,              // the 8087's instruction `x87` (floats.hpp), with the memory a if there is one
    Lahf,             // the flags put into AH
    Nothing, Align,   // Align: a `nop` where the place after it would be odd
};

constexpr bool is_arithmetic(Mop op) { return op >= Mop::Add && op <= Mop::Cmp; }

enum class Condition : std::uint8_t {
    Overflow, NoOverflow, Below, AboveEqual, Equal, NotEqual, BelowEqual, Above, Sign, NoSign, Parity, NoParity, Less, GreaterEqual, LessEqual, Greater,
};
constexpr Condition opposite(Condition c) { return static_cast<Condition>(static_cast<std::uint8_t>(c) ^ 1); }
Condition condition_of(Relation r, bool with_sign);

struct Operand {
    enum class Kind : std::uint8_t { None, Register, Immediate, Memory };
    enum class Part : std::uint8_t { Word, Low, High };
    Kind kind = Kind::None;
    Part part = Part::Word;
    Reg reg = kNoReg;               // Register
    // Memory: segment:[base+index+value+symbol]
    Reg segment = kNoReg;           // (none: what the base implies)
    Reg base = kNoReg, index = kNoReg;
    bool of_segment = false, is_volatile = false;
    std::int32_t value = 0;         // Immediate too
    SymbolId symbol = 0;            // Immediate too: its offset, or with `of_segment` its segment
    int local = -1;                 // Memory: of this local, `value` from its start (until the frame is laid out)

    bool is_register() const { return kind == Kind::Register; }
    bool is_memory() const { return kind == Kind::Memory; }
    bool is_immediate() const { return kind == Kind::Immediate; }
    bool is_constant() const { return kind == Kind::Immediate && symbol == 0; }
    friend bool operator==(const Operand&, const Operand&) = default;
};
Operand in(Reg r, Operand::Part part = Operand::Part::Word);
Operand immediate(std::int32_t value);
Operand address_of(SymbolId symbol, std::int32_t value);
Operand segment_of(SymbolId symbol);

struct Ins {
    Mop op = Mop::Nothing;
    std::uint16_t line = 0;         // of the source; 0: that of the instruction before
    std::uint16_t block = 0;        // Step::block
    bool after_way_in = false;      // the function's body begins with it
    bool begins_way_out = false;
    int size = 2;                   // the operands' bytes (4: by the 80386; AX, CX, DX are EAX, ECX, EDX then)
    Operand a, b, c;
    Condition condition = Condition::Equal;
    int label = -1;
    std::vector<int> targets;       // JumpTable
    bool even_table = false;        // ... it is put at an even place
    SymbolId symbol = 0;            // Call
    bool far_call = false;          // Call, CallThrough, Return
    bool push_cs = false;           // Call
    bool whole = false;             // a byte is written and the register's other half holds nothing (its old value is not needed)
    bool counts_down = false;       // JumpIf not equal: takes 1 off CX first, and asks whether that is 0 (`loop`)
    bool lazy = false;              // a copy that is made as late as it can be
    bool at_once = false;           // 2 is added by one instruction, not by two inc
    bool of_variable = false;       // Cmp: what is compared is a variable in its register
    bool of_halves = false;         // Cmp, Or, Mov of a number to memory: one of the two that do a long's halves
    bool stays = false;             // Jump: what it leads to is not put in its place
    bool full = false;              // Jump, JumpIf: with the distance in two bytes, however near it is; Sub and the like: a small number in two as well
    bool exchanges = false;         // a copy whose source holds nothing afterwards: xchg is a byte shorter
    bool at_entry = false;          // a parameter put into its register
    bool stores_argument = false;   // at the function's start: what a register holds of a parameter, put into the frame (a `push` in the end)
    bool is_given = false;          // ... and it is no parameter: what the frame held when the function began
    bool of_long = false;           // the low word of a long variable is put into its register: after it is pushed
    RegSet gives = 0;               // Return: the registers the result is in
    bool without_sign = false;      // Call: of the routine that multiplies, both values have no sign
    bool divides_late = false;      // Call: of a routine that divides: what it divides by is not looked for where it was pushed
    bool keeps_segment = false;     // Call: ES is the same afterwards
    RegSet takes = 0;               // Call: the registers it is given values in
    int x87 = 0;                    // X87
    bool emulated = false;          // ... an emulator may do it
    Library library = Library::None;   // InPlace
    bool crosses = false;           // InPlace: ES and DS change places with DI and SI
    int pops = 0;                   // Return, Call, CallThrough: the bytes of arguments the function called takes off the stack
    RegSet loses = 0;               // Call, CallThrough: the registers that are not the same afterwards beside AX, BX, CX, DX and ES
    std::shared_ptr<const InlineCode> code;   // Call: this is there in the place of the call

    friend bool operator==(const Ins&, const Ins&) = default;   // (the notes count too: see same_instruction)
};
// Whether they are the same instruction. Every pass that joins or drops equal ones goes by this. All an instruction says counts, the 8087's and the
// bytes of inline code too, but for the notes on where it came from.
bool same_instruction(const Ins& x, const Ins& y);

// A few registers, in the order they were put in. (No instruction has more than kMost: what memory it reads and writes, and registers of its own.)
class Registers {
public:
    void push_back(Reg r) { some_[size_++] = r; }
    const Reg* begin() const { return some_.data(); }
    const Reg* end() const { return some_.data() + size_; }
    std::size_t size() const { return size_; }
    bool empty() const { return size_ == 0; }

private:
    static constexpr std::size_t kMost = 16;
    std::array<Reg, kMost> some_;
    std::uint8_t size_ = 0;
};

// The registers an instruction reads and writes.
struct Effects {
    Registers reads, writes;
    bool reads_memory = false, writes_memory = false;
};
Effects effects_of(const Ins& ins);
// The same as a bit for each register, for code without any above 63.
struct RegisterBits {
    std::uint64_t reads = 0, writes = 0;
};
RegisterBits register_bits_of(const Ins& ins);

// The code's bytes. Every register is the processor's own by now, and every memory operand's place is known.
MachineCode encode(const std::vector<Ins>& code, int labels, int processor);

// The code as text, a line for each instruction: for tests and for finding faults.
std::string text_of(const std::vector<Ins>& code);

}  // namespace cb::build::codegen16
