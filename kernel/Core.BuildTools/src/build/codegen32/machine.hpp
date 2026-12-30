// The instructions CodeBreaker's own 32-bit code generator works with, and their bytes. Registers below kFirstVirtual are the processor's, the
// others wait to be given one (colour.hpp).
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "build/codegen16/codegen16.hpp"

namespace cb::build::codegen32 {

using codegen16::MachineCode;
using codegen16::Relation;
using codegen16::SymbolId;

using Reg = std::uint32_t;
inline constexpr Reg EAX = 0, ECX = 1, EDX = 2, EBX = 3, ESP = 4, EBP = 5, ESI = 6, EDI = 7;
inline constexpr Reg kFirstVirtual = 8;
inline constexpr Reg kNoReg = 0xFFFFFFFF;
// The symbols of a table of jumps, `n` its number: its addresses, and the bytes that say which of them.
constexpr SymbolId addresses_of_table(int n) { return 0xFFFE0000 + 2 * static_cast<SymbolId>(n); }
constexpr SymbolId bytes_of_table(int n) { return addresses_of_table(n) + 1; }
constexpr bool is_table(SymbolId s) { return s >= 0xFFFE0000 && s < 0xFFFF0000; }
constexpr bool is_virtual(Reg r) { return r >= kFirstVirtual && r != kNoReg; }

// A set of the processor's registers, a bit for each.
using RegSet = std::uint8_t;
constexpr RegSet bit(Reg r) { return static_cast<RegSet>(1u << r); }
inline constexpr RegSet kLostInCall = 1u << EAX | 1u << ECX | 1u << EDX;
inline constexpr RegSet kWithBytes = kLostInCall | 1u << EBX;     // those whose low byte has a name

enum class Mop : std::uint8_t {
    Add, Or, Adc, Sbb, And, Sub, Xor, Cmp,    // (in the processor's own order)
    Mov, Test, Inc, Dec, Neg, Not,
    Imul,             // a *= b; with c: a = b * c, a number
    Div, Idiv,        // EDX:EAX by a
    Cdq,
    ZeroEdx,          // EDX = 0, before Div
    Shl, Shr, Sar, Rol, Ror,    // by b: a number or CL
    MovZero, MovSign, // a = b, of `size` bytes, made wider without or with its sign
    Lea, Push,
    Call,             // of `symbol`
    CallThrough,      // of the address a
    Jump, JumpIf, Label, Return,
    JumpTable,        // to the address at a, one of `targets`
    MakeFrame, DropFrame,    // push ebp; mov ebp,esp / mov esp,ebp (with `size` 1), pop ebp
    Pop,
    Nothing,
    ReturnPart,       // of a part of the function that is called: a filter, a __finally block, what C++ runs for a state or an exception
    CallLabel,        // of the function's own code at `label`
    Raw,              // `bytes`, then the operand a with `extension` in the place of its register
    JumpAway,         // to the function `symbol`, which returns for this one
    Float,            // of the coprocessor, as Raw: a, when there is one, has `size` bytes and is only read, or only written. They stay in their order.
};

enum class Condition : std::uint8_t {
    Overflow, NoOverflow, Below, AboveEqual, Equal, NotEqual, BelowEqual, Above, Sign, NoSign, Parity, NoParity, Less, GreaterEqual, LessEqual, Greater,
};
constexpr bool is_shift(Mop op) { return op == Mop::Shl || op == Mop::Shr || op == Mop::Sar || op == Mop::Rol || op == Mop::Ror; }
constexpr Condition opposite(Condition c) { return static_cast<Condition>(static_cast<std::uint8_t>(c) ^ 1); }
Condition condition_of(Relation r, bool with_sign);

struct Operand {
    enum class Kind : std::uint8_t { None, Register, Immediate, Memory };
    Kind kind = Kind::None;
    Reg reg = kNoReg;               // Register
    // Memory: [base+index*scale+value+symbol], or a place in `local` until the frame is laid out
    Reg base = kNoReg, index = kNoReg;
    int scale = 1;
    std::int32_t value = 0;         // Immediate too
    SymbolId symbol = 0;            // Immediate too
    int local = -1;
    bool is_volatile = false;
    bool high = false;              // Register: AH, CH, DH or BH

    bool is_register() const { return kind == Kind::Register; }
    bool is_memory() const { return kind == Kind::Memory; }
    bool is_immediate() const { return kind == Kind::Immediate; }
    bool is_number() const { return kind == Kind::Immediate && symbol == 0; }
    friend bool operator==(const Operand&, const Operand&) = default;
};
Operand in(Reg r);
Operand number(std::int32_t value);

struct Ins {
    Mop op = Mop::Nothing;
    int size = 4;                   // the operands' bytes
    Operand a, b, c;
    Condition condition = Condition::Equal;
    int label = -1;                 // Jump, JumpIf, Label; JumpTable: the table's number
    std::vector<int> targets;       // JumpTable: the labels its addresses are of
    std::vector<std::uint8_t> places;    // ... and the bytes, when it has some
    SymbolId symbol = 0;            // Call
    RegSet takes = 0;               // Call, Raw: the registers it is given values in; Return, ReturnPart: those the result is in
    RegSet changes = 0;             // Float: EAX, when it leaves a comparison in the flags by way of it. Raw: the registers it writes; none: not told, and it stays in the code of whole.cpp. Call: those besides EAX, ECX, EDX
    int pops = 0;                   // Return: the bytes of arguments it takes off the stack; Call, CallThrough: those the function called takes off
    std::vector<std::uint8_t> bytes;    // Raw, Float
    bool is_assembly = false;       // Raw: written in assembly by the C itself. Its flags, ESI and EDI go on from one piece to the next
    struct Patch {                  // ... `size` of them: a number, or an address of `symbol`, `relative` to the byte behind it
        std::size_t at = 0;
        bool relative = false;
        SymbolId symbol = 0;
        std::int32_t plus = 0;
        int label = -1;             // or the distance to this label; with `symbol`, the function's own, the label's address
        int size = 4;
        bool section = false;       // the segment of `symbol`, 2 bytes
        friend bool operator==(const Patch&, const Patch&) = default;
    };
    std::vector<Patch> patches;
    int extension = 0;
    bool written = false;           // a Jump or JumpIf of assembly: it stays as it is, if it goes to the next instruction too
    bool pops_unknown = false;      // a call after which ESP is not known: it is set again (frame.hpp: set_stack)
    int part = 0;                   // which part of the function it is in; 0: none that is called
    int pushed = 0;                 // the bytes that are on the stack below the frame when it begins
    struct Told {                   // for a debugger alone: no code depends on it, and two instructions are the same without it
        int line = 0;               // of the source; 0: that of the one before
        enum class Way : std::uint8_t { None, In, Out };
        Way way = Way::None;        // it belongs to the way into the function, or out of it
        friend bool operator==(const Told&, const Told&) { return true; }
    };
    Told told;

    // Whether they are the same instruction: every pass that asks goes by this, and everything said above counts, bytes and relocations too.
    friend bool operator==(const Ins&, const Ins&) = default;
};

// Every register an instruction names or implies: `use` for those it reads, `define` for those it writes (one it changes is given to both, `use` first).
struct Effects {
    std::vector<Reg> reads, writes;
    bool reads_memory = false, writes_memory = false, reads_flags = false, writes_flags = false;
};
Effects effects_of(const Ins& ins);
// Whether its first operand is written; whether what was in it is read too.
bool writes_first(const Ins& ins);
bool reads_first(const Ins& ins);
bool ends_block(Mop op);
// The labels an instruction leads to.
template <class I, class F>
void each_target(I& i, F&& f) {
    if (i.op == Mop::Jump || i.op == Mop::JumpIf) f(i.label);
    if (i.op == Mop::JumpTable)
        for (auto& t : i.targets) f(t);
}

// The code's bytes. Every register is the processor's own by now, and every memory operand's place is known.
// `even_tables`: its tables of jumps are at addresses in fours. `places`: where each label is.
// A call that is the last thing done, of a function that takes nothing off the stack, becomes a jump; `taken` says where a call has that number. What the
// caller of a stub gave is then where the function called looks for it, though the C of the stub does not say so. (Not what Microsoft's compiler makes.)
// Whether it may raise an exception of the processor, calls aside.
bool may_fault(const Ins& i);
void jump_to_last_calls(std::vector<Ins>& code, int Ins::* taken);

MachineCode encode(const std::vector<Ins>& code, int labels, bool even_tables, std::vector<std::uint32_t>* places = nullptr);
// Those of `code` from `first` on that have no line yet get this one.
void tell_line(std::vector<Ins>& code, std::size_t first, int line);
// The ways out get the line of the function's end.
void tell_end_line(std::vector<Ins>& code, int line);

// The code as text, a line for each instruction: for finding faults.
std::string text_of(const std::vector<Ins>& code);

}  // namespace cb::build::codegen32
