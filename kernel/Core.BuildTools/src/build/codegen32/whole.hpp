// The generator that takes every C function: the whole language, with little done for speed or size. It makes the code of /Od, and that of a function
// the optimizing generator (codegen32.hpp) does not know yet. The shapes are those of Visual C++ 2.0's unoptimized code, measured.
#pragma once

#include <cstdint>
#include <deque>
#include <functional>
#include <string>
#include <vector>

#include "build/codegen32/left_over.hpp"
#include "build/codegen32/machine.hpp"

namespace cb::build::codegen32::whole {

// (a pointer is a U32; long double is a double)
enum class Type : std::uint8_t { Void, I8, U8, I16, U16, I32, U32, I64, U64, F32, F64, Record };

constexpr int size_of(Type t) {
    switch (t) {
    case Type::Void: case Type::Record: return 0;      // (a record's is in its node)
    case Type::I8: case Type::U8: return 1;
    case Type::I16: case Type::U16: return 2;
    case Type::I32: case Type::U32: case Type::F32: return 4;
    case Type::I64: case Type::U64: case Type::F64: return 8;
    }
    return 0;
}
constexpr bool is_float(Type t) { return t == Type::F32 || t == Type::F64; }
constexpr bool is_long(Type t) { return t == Type::I64 || t == Type::U64; }
constexpr bool is_signed(Type t) { return t == Type::I8 || t == Type::I16 || t == Type::I32 || t == Type::I64; }

enum class Op : std::uint8_t {
    Constant,         // value
    Number,           // number, an F32 or an F64
    LocalAddress,     // the address of `local` plus value
    GlobalAddress,    // the address of `symbol` plus value, a function's too
    ThreadAddress,    // the address of the thread's own `symbol` plus value
    BitField,         // the place of `width` bits from `start` on in the word of `type` at the address a: only below Load, Assign and Update
    Load,             // what is at the address a
    Assign,           // at the address a: b. Its value is b as `type`; a record's is where it is
    Update,           // at the address a: itself `binary` b, worked out as `wide`. Its value is the new one, or the old one with `old_value`
    Negate, Complement, Not,
    Add, Sub, Mul, Div, Mod, And, Or, Xor, Shl, Shr,   // both sides of `type`; a shift's b is a U32
    Absolute,         // a without its sign, an I32
    RotateLeft, RotateRight,    // the 32 bits of a moved round by b places, a U32
    Length,           // how many bytes from the address a on are not 0, and one more: a U32
    CompareStrings,   // of the texts at a and b: -1, 0 or 1
    CompareBytes,     // of c bytes at a and b: -1, 0 or 1; `in_fours`: only whether it is 0 counts
    Compare,          // a `relation` b, both of one type: 0 or 1
    AndAnd, OrOr,
    Choose,           // a ? b : c
    Comma,            // a, then b
    Cast,             // a as `type`; of a record as a U32: its address
    Call,             // a: the function's address; arguments in the order of the C
    InPlace,          // the machine code `code`, its arguments in the registers it says
    Math,             // `math` of a (and b), F64
    Alloca,           // a bytes of the stack
    ExceptionCode,    // of the handler of the scope `value`
    ExceptionInfo,    // in a filter: the address of the two pointers
    State,            // C++: `value` is the state from here on, written with `size` bytes: 4, or 1 when the old and the new one are both known and 0 to 255
    RunCleanup,       // C++: the body of the cleanup `value` runs here
    Fill,             // from the address a on: c times the low `size` bytes (1, 2, 4) of b
    Move,             // from the address a on: c times `size` bytes from the address b on, one after the other. Both only as a whole statement
    MakeArgument,     // only as an argument of a Call, a Record: `size` bytes of the stack are its place, whose address goes into the U32 at the address a; then b makes it there
};

enum class Math : std::uint8_t { Fabs, Sqrt, Sin, Cos, Tan, Atan, Atan2, Log, Log10, Exp, Pow, Fmod, Acos, Asin, Cosh, Sinh, Tanh };

// Where a value is handed over: the registers it is in, its low bytes first. Of the coprocessor's stack: one with `reg` kNoReg.
struct Part {
    Reg reg = kNoReg;
    int size = 4;
    bool high = false;              // AH, CH, DH, BH
    bool operator==(const Part&) const = default;
};
using Parts = std::vector<Part>;

// A convention that is not one of Microsoft's: `#pragma aux`, __watcall and their like.
struct Passing {
    std::vector<Parts> arguments;   // by its number; empty: on the stack
    Parts result;                   // empty: EAX, EDX:EAX or ST(0) as for any function
    Reg record = kNoReg;            // the address of a record's place; none: on the stack
    RegSet keeps = 0;               // the registers it leaves as they were
    bool first_to_last = false;     // the arguments pushed: the first one first
    bool reserves = false;          // those in registers have room on the stack too
    bool loses_ds = false, loses_es = false;
};

// Machine code that stands in the C: __asm, and the functions of `#pragma aux` and of the front end that are bytes.
struct InPlaceCode {
    struct Patch {
        std::size_t at = 0;         // 4 bytes; 2 with `section`; 1 of a jump that has no longer form (loop, jecxz)
        int size = 4;
        bool relative = false;      // ... from behind them
        SymbolId symbol = 0;
        int local = -1;             // the place of this local, from EBP
        int label = -1;             // or the distance to this label
        std::int32_t plus = 0;
        bool section = false;       // the segment of `symbol`, as Visual C++ has it in an object
        // Made 1 byte where that is enough, a jump's E9 and 0F 8x too. For that, no distance across it may be in the bytes: such a jump is a patch as well.
        int modrm = 0;              // of a `local`: how many bytes before `at` its ModRM byte stands (1, or 2 with a SIB byte); 0: always 4
        bool shortens = false;      // of a `label`
    };
    std::vector<std::uint8_t> bytes;
    std::vector<Patch> patches;     // in order
    struct Label {
        std::size_t at = 0;
        int label = 0;
    };
    std::vector<Label> labels;      // that stand in it, in order
    std::vector<RegSet> arguments;  // where each has to be; 0: pushed
    RegSet result = 0;              // empty: EAX, EDX:EAX or ST(0) as for any function
    bool caller_pops = false;       // the arguments pushed
    RegSet writes = 0xFF;           // of EBX, ESI, EDI: the others are not saved for it
};

struct Node {
    Op op = Op::Constant;
    Type type = Type::Void;
    std::int64_t value = 0;
    double number = 0;
    int size = 0;                   // of a record
    int local = -1;
    SymbolId symbol = 0;
    int start = 0, width = 0;       // BitField
    Op binary = Op::Add;            // Update
    Type wide = Type::I32;          // Update
    Relation relation = Relation::Equal;
    Math math = Math::Fabs;
    bool old_value = false;         // Update
    bool downwards = false;         // Move: each lies below the one before
    bool in_fours = false;          // Fill, Move: it may be done four bytes at once; b of a Fill has them all
    bool is_volatile = false;
    bool callee_pops = false;       // Call
    bool pops_unknown = false;      // Call: whether the function called takes its arguments off the stack is not said: the way out sets ESP again
    bool this_in_ecx = false;       // Call: thiscall, the first argument in ECX
    bool fastcall = false;          // Call: the first two arguments of 4 bytes and less in ECX and EDX
    Node* a = nullptr;
    Node* b = nullptr;
    Node* c = nullptr;
    const InPlaceCode* code = nullptr;
    const Passing* passing = nullptr;       // Call, InPlace: in place of thiscall, fastcall and of what `code` says of registers
    std::vector<Node*> arguments;
};

struct Case {
    std::int64_t value;
    int label;
};

struct Step {
    enum class Kind : std::uint8_t {
        Evaluate, Label, Jump, Branch, Switch,
        Return,           // with its value or none
        SetScope,         // the scope `label` holds from here on (-1: none)
        Unwind,           // the scopes inside `label` are left: their __finally blocks run
        Filter,           // the filter of the scope `label` begins: its value is FilterEnd's, and the handler follows that
        FilterEnd,
        Finally,          // the __finally block of the scope `label`, up to EndFinally: called here, and by the unwinding
        EndFinally,
        Cleanup,          // C++: what the unwinding does for a state, number `label`, up to EndCleanup; control does not run into it
        EndCleanup,
        Catch,            // C++: the handler `label`; control does not run into it, and it is left by EndCatch only
        EndCatch,         // ... the function goes on at `label`
    };
    Kind kind = Kind::Evaluate;
    Node* value = nullptr;
    int label = -1;                 // Switch: the default one, or -1
    bool when = true;               // Branch: jumps when the value is not 0 (true) or is 0 (false)
    bool unwinds = false;           // Return: out of a scope
    bool has_try = false;           // Catch: it holds a try of its own
    std::vector<Case> cases;
    int line = 0;                   // of the source; 0: not told
};

struct Local {
    int size = 4;
    bool parameter = false;
    int offset = 0;                 // a parameter's, from the first one on the stack
    int passed = -1;                // ... or the register it arrives in
    Parts parts;                    // ... or, with Function::passing, what it arrives in
    LeftOver left_over;             // no parameter, and nothing gives it a value: what it stands for
};

struct Scope {
    int parent = -1;
    bool is_finally = false;
};

struct Function {
    std::vector<Local> locals;
    std::vector<Step> body;
    std::vector<Scope> scopes;      // of __try
    int labels = 0;
    int end_line = 0;               // of the source, for the way out; 0: not told
    Type result = Type::Void;
    int result_size = 0;            // a record's
    bool result_by_pointer = false; // C++: whatever its size, the caller says where a record goes
    int pops = 0;                   // the bytes of arguments it takes off the stack, without the pointer to a record's place
    bool pops_pointer = false;      // ... which it takes off too
    const Passing* passing = nullptr;       // its own convention, when that is not one of Microsoft's
    bool framed = false;            // /Oy-: always with EBP
    bool exact_floats = false;      // /Op: a float that is converted or assigned has no more digits than its type
    bool naked = false;
    bool optimize = false;          // not /Od
    bool favour_size = false;
    bool gives_registers = false;   // with `optimize`: what the frame would hold gets registers (shorten.hpp)
    bool shortest = false;          // with `gives_registers` and `favour_size`: shorter than Microsoft's compiler makes it
    bool traced = false;            // every variable stays in the frame and every line apart, for a debugger that is told no other places (our own front end tells what there is)
    bool returns_twice = false;             // it calls setjmp: its variables stay in memory
    bool old_handler = false;       // Visual C++ 1.10: the scopes are for _except_handler2, not _except_handler3
    bool cpp_frame = false;         // C++: states to unwind; not together with `scopes` or Alloca. Every local is in memory
    bool cpp_catches = false;       // ... and try blocks
    SymbolId cpp_table = 0;         // ... what ___CxxFrameHandler is given: the caller of generate() makes it of Result::cleanups, catches and places
    SymbolId self = 0;              // ... the function itself
    SymbolId scope_table = 0;       // with scopes: the name of the table the caller of generate() makes of Result::scopes
    std::function<SymbolId(const char*)> routine;      // a name of the library's, as C writes it
    std::function<SymbolId(double, bool)> number;      // a constant in the data: a double, or a float
    std::deque<Node> pool;

    Node* make(Op op, Type type, Node* a = nullptr, Node* b = nullptr) {
        Node& n = pool.emplace_back();
        n.op = op;
        n.type = type;
        n.a = a;
        n.b = b;
        return &n;
    }
    Node* constant(Type type, std::int64_t value) {
        Node* n = make(Op::Constant, type);
        n->value = value;
        return n;
    }
};

// A line of the table __except_handler3 reads: places in the function; filter 0 for a __finally.
struct ScopeEntry {
    int parent = -1;
    std::uint32_t filter = 0, handler = 0;
    std::uint32_t end = 0;      // of the part that the library calls, a filter or the body of a __finally; 0: not known
    bool is_finally = false;
};

struct Result {
    struct Line {
        std::uint32_t at = 0;
        int line = 0;
    };
    std::vector<Line> lines;                // where the code of each statement with a line begins
    std::vector<int> places;                // of each local from EBP; empty when the code has no EBP
    std::uint32_t body = 0, end = 0;        // where the prologue ends, where the epilogue begins
    MachineCode code;
    std::vector<ScopeEntry> scopes;
    std::vector<std::uint32_t> cleanups, catches;      // C++: where the body of each begins
};

// Throws std::logic_error for a tree that is no C function.
Result generate(Function& function, std::string* steps = nullptr);

// Whether generate() makes more of one of its loops than the optimizing generator: a string instruction, or addresses that go along with the counter.
bool is_better_in_loops(Function& function);

constexpr bool in_registers(int record_size) { return record_size == 1 || record_size == 2 || record_size == 4 || record_size == 8; }

}  // namespace cb::build::codegen32::whole
