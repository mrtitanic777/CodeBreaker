// The input of CodeBreaker's own 16-bit code generator: one C function as a typed tree. It knows nothing of the front end that made it
// (docs/development/own-compiler.md).
#pragma once

#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace cb::build::codegen16 {

// A value's type. A near pointer is a U16; Far is a segment and an offset, of which arithmetic changes only the offset.
enum class Type : std::uint8_t { Void, I8, U8, I16, U16, I32, U32, Far, F32, F64, F80 };

constexpr int size_of(Type t) {
    switch (t) {
    case Type::Void: return 0;
    case Type::I8: case Type::U8: return 1;
    case Type::I16: case Type::U16: return 2;
    case Type::I32: case Type::U32: case Type::Far: case Type::F32: return 4;
    case Type::F64: return 8;
    case Type::F80: return 10;
    }
    return 0;
}
constexpr bool is_float(Type t) { return t == Type::F32 || t == Type::F64 || t == Type::F80; }
constexpr bool is_signed(Type t) { return t == Type::I8 || t == Type::I16 || t == Type::I32; }

enum class Op : std::uint8_t {
    Constant,         // value
    LocalAddress,     // the near address of `local` plus value
    GlobalAddress,    // the address of `symbol` plus value: near (U16) or Far
    CodeAddress,      // the address of the function `symbol`: near (U16) or Far
    SegmentOf,        // the selector of `symbol`'s segment
    SegmentRegister,  // what the segment register `value` (Reg::ES ... Reg::DS) holds
    Load,             // what is at the address a
    Assign,           // at the address a: b. Its value is b as `type`
    Update,           // at the address a: itself `binary` b. Its value is the new one, or the old one with `old_value`
    Negate, Complement, Not,
    Add, Sub, Mul, Div, Mod, And, Or, Xor, Shl, Shr,   // (Shr keeps the sign when `type` is signed)
    Compare,          // a `relation` b, as the type of a: 0 or 1
    AndAnd, OrOr,
    Choose,           // a ? b : c
    Comma,            // a, then b
    Cast,          // a as `type`
    MakeFar,          // the segment a, the offset b
    HugeStep,         // the far pointer a, `value` bytes further (-8000h ... 7FFFh), its segment b more or less when the offset runs over: b is a number's name.
                      // `old_value`: what a was is wanted beside it
    Call,             // a: the function's address; arguments in the order of the C
    Copy,             // the `value` bytes of a record at the address b, put at the address a. It has no value
    Fill,             // at the address a: the byte or word b, c times one after the other. It has no value
    Move,             // c times `value` bytes, 1 or 2, from the address b on to the address a, the lowest first. It has no value
    Scan,             // the bytes from the far address a on are read up to and with the first 0, at most c: what is left of c then
    Record,           // the `value` bytes of a record at the address a, as an argument
    MakeArgument,     // an argument of a call that is an object of `value` bytes, made where it is pushed: room for it is made on the stack, its near address is put
                      // at the address a, and b, worked out for its effect, makes it there. It is volatile, and so is what reads that address
    Absolute,         // a without its sign
    RotateLeft, RotateRight,   // the bits of a moved round by b places, a word; of 2 or 4 bytes
    FloatStep,        // one instruction of the 8087 (`value`, floats.hpp), with what is at the address a if there is one. It has no value
    FloatStatus,      // what the last comparison of the 8087 found, as its status word has it
};

// The library's functions that are done where they are called (/Oi, #pragma intrinsic).
enum class Library : std::uint8_t { None, Strcpy, Strcat, Strlen, Strcmp, Memcpy, Memset, Memcmp };

enum class Relation : std::uint8_t { Equal, NotEqual, Less, LessEqual, Greater, GreaterEqual };

constexpr Relation opposite(Relation r) {
    switch (r) {
    case Relation::Equal: return Relation::NotEqual;
    case Relation::NotEqual: return Relation::Equal;
    case Relation::Less: return Relation::GreaterEqual;
    case Relation::LessEqual: return Relation::Greater;
    case Relation::Greater: return Relation::LessEqual;
    case Relation::GreaterEqual: return Relation::Less;
    }
    return r;
}
// The relation of b and a when a `r` b.
constexpr Relation swapped(Relation r) {
    switch (r) {
    case Relation::Less: return Relation::Greater;
    case Relation::LessEqual: return Relation::GreaterEqual;
    case Relation::Greater: return Relation::Less;
    case Relation::GreaterEqual: return Relation::LessEqual;
    default: return r;
    }
}

// A name of the module, by the number its owner gave it (0: none).
using SymbolId = std::uint32_t;

// A place in the code the linker fills in.
struct Fixup {
    // (Emulator: an instruction of the 8087 begins there, which an emulator may put a call in the place of. `plus` is the segment register that
    // reaches its operand when it is not the usual one, and kWaits for an `fwait` alone)
    enum class Kind : std::uint8_t { Offset, Segment, FarPointer, NearCall, Emulator };
    static constexpr std::int32_t kWaits = 1;
    std::uint32_t at = 0;
    Kind kind = Kind::Offset;
    SymbolId symbol = 0;
    std::int32_t plus = 0;
    friend bool operator==(const Fixup&, const Fixup&) = default;
};

// Code that is there as bytes: inline assembly, and what a #pragma aux has done in the place of a call.
struct InlineCode {
    struct InFrame {        // the word at `at` is how far `plus` bytes into the local are from BP
        std::uint32_t at;
        int local;
        std::int32_t plus;
        friend bool operator==(const InFrame&, const InFrame&) = default;
    };
    struct Place {          // `label`, one of the function's: it stands at `at`, or the word there is how far it is from behind that word (or byte), and `plus`
        std::uint32_t at;
        int label;
        std::int32_t plus = 0;
        bool is_short = false;      // it is a byte
        friend bool operator==(const Place&, const Place&) = default;
    };
    std::vector<std::uint8_t> bytes;
    std::vector<Fixup> fixups;
    std::vector<InFrame> in_frame;
    std::vector<Place> labels, jumps;       // (Function::quick only, where nothing is kept in a register from one statement to the next)
    friend bool operator==(const InlineCode&, const InlineCode&) = default;
};

struct Node {
    Op op = Op::Constant;
    Type type = Type::Void;
    std::int32_t value = 0;
    int local = -1;                 // LocalAddress; Constant: the variable that has just been given this number
    SymbolId symbol = 0;            // FloatStep, FloatStatus: the library's routine that does it, or 0
    SymbolId far_symbol = 0;        // FloatStep: the routine for an address in ES:BX
    Op binary = Op::Add;            // Update. Its Mul, Div and Mod are worked out as the type of b (Function::quick only)
    Relation relation = Relation::Equal;
    bool old_value = false;         // Update, HugeStep
    bool is_volatile = false;       // Load, Assign, Update
    bool pascal = false;            // Call: arguments pushed first to last
    bool callee_pops = false;       // Call: the function called takes them off the stack
    bool pops_unknown = false;      // Call: ... or not, the C does not say: the way out sets ESP again (32 bits)
    bool same_segment = false;      // Call: of a far function in the caller's own segment
    Library library = Library::None;   // Call: of this function, done in place (`a` is null). What strcpy, strcat, memcpy and memset give is not made
    bool of_variable = false;       // Call: its result was put in a variable that has other values too
    bool is_narrowed = false;       // Load: a byte of what the C reads whole
    bool of_code = false;           // SegmentOf: of a function's
    bool in_place = false;          // it is what `a *= b` gives
    bool of_address = false;        // Add, Sub: it gives an address
    bool divides_late = false;      // Div, Mod of longs: the 80386 has the divisor from the stack after what is divided
    bool on_float_stack = false;    // Call: of a routine of the library that takes and gives floating values on the 8087's stack, and leaves the others there alone
    bool by_bytes = false;          // Fill, Move: of bytes, and they are written one by one, not in words
    Node* a = nullptr;
    Node* b = nullptr;
    Node* c = nullptr;
    std::vector<Node*> arguments;
    // Call: beside them, the register each is passed in (Reg::AX, DX or BX; 4 bytes in DX:AX are AX) or -1 for the stack. Empty: all are on the stack.
    std::vector<std::int8_t> registers;
    // Call, of functions that have rules of their own
    bool by_stack = false;          // the registers may be any, and the arguments, each a word, get into them by way of the stack
    bool pushes_flags = false;      // of an interrupt function: it returns as from an interrupt
    std::uint16_t loses = 0;        // the registers (a bit for each Reg) it does not leave as they were, beside AX, BX, CX, DX and ES
    std::int8_t gives_low = -1;     // the registers its result is in when they are not AX and DX:AX
    std::int8_t gives_high = -1;
    std::shared_ptr<const InlineCode> code;   // it is done here, by this (`a` is the address of no function then)
};

struct Case {
    std::uint32_t value;
    int label;
};

struct Step {
    enum class Kind : std::uint8_t { Evaluate, Label, Jump, Branch, Return, Switch };
    Kind kind = Kind::Evaluate;
    Node* value = nullptr;          // Evaluate, Branch, Switch; Return: null for none
    int label = -1;                 // Label, Jump, Branch; Switch: the default one
    bool when = true;               // Branch: jumps when the value is not 0 (true) or is 0 (false)
    bool repeats = false;           // Branch: at the end of a loop, back to its start
    bool enters = false;            // Evaluate: done once before the loop that follows, and only when it runs at all
    bool counts = false;            // Evaluate: it gives how often a loop runs, which has a spare word of the frame
    bool leaves = false;            // Branch: it was `if (x) break;` or the like, a jump of its own; Jump: it is made as it stands
    std::vector<Case> cases;        // Switch
    int end = -1;                   // Switch: the label after it; only for code that is not optimized
    int line = 0;                   // of the source; 0: not told
    int block = 0;                  // the block it stands in (Function::blocks)
};

struct Local {
    int size = 2;
    Type type = Type::I16;          // Void: a record or an array
    bool parameter = false;
    int declared = 0;               // where its declaration stands among all others
    int block = 0;                  // the block it is declared in (Function::blocks)
    int offset = 0;                 // a parameter: its place after the return address
    int left_in = -1;               // no parameter, and nothing gives it a value: the register whose content it stands for (codegen32/left_over.hpp)
    bool left_by_call = false;      // ... as the call before leaves it
    int passed = -1;                // ... or the register it arrives in (Reg::AX, DX or BX; 4 bytes in DX:AX are AX); -1: the stack
    bool is_volatile = false;
    bool wants_register = false;    // of the register class
    bool is_record = false;         // a record or an array
    bool is_given = false;          // no parameter, but read before anything is put in it: it has what its place in the frame holds
    bool may_be_ungiven = false;    // the C itself, before anything is moved in it, may read it so (note_ungiven)
    bool has_address = false;       // its address is used as a value
    bool stored_whole = false;      // a long: both halves are stored when one is read from the frame (lends_a_variable)
    bool has_place = false;         // it has its place in the frame even when nothing reaches it there any more
    bool makes_frame = false;       // ... and there is a frame for that place alone
    int room = 0;                   // the bytes its place in the frame takes, when that is more than its size
    bool stays = false;             // it is read from the frame only: loops have their own copies of it (kept.hpp)
    enum class Shared : std::uint8_t { No, Value, Pointer };
    Shared shared = Shared::No;     // it holds what a piece of code uses more than once (repeated.hpp)
    int variable = -1;              // the local of the function as it was given whose value it holds; -1: none's
    int home = -1;                  // the local whose place in the frame it has: one that held another value before (webs.hpp); -1: its own

    bool arrives() const { return parameter || is_given; }
};

// How floating point is done: by the 8087's instructions, which an emulator may take over (/FPi) or not (/FPi87), or by calls of the library (/FPa, /FPc).
enum class FloatCode : std::uint8_t { Emulated, Inline, Calls };

// How a function begins and ends.
enum class Entry : std::uint8_t {
    Usual,
    SavesRegisters,   // _saveregs: every register is as it was afterwards, but for the result
    Interrupt,        // so are they all, the parameters are what is saved of them, and it returns as from an interrupt
    Naked,            // it has nothing but what it says itself
};

struct Function {
    std::vector<Local> locals;      // the parameters too
    std::vector<int> declared;      // where the declaration of SymbolId n + 1 stands among all others
    std::vector<Step> body;
    std::vector<int> blocks{-1};    // each block's surrounding one; 0 is the function (quick only)
    int labels = 0;                 // labels are numbers below this
    int line = 0, end_line = 0;     // of the source, for what is done on the way in and out; 0: not told
    int spare_words = 0;            // words of the frame that nothing uses: Microsoft C leaves one for the times a loop is counted down
    Type result = Type::Void;
    bool far_code = false;          // it is called far, and returns so
    bool far_routines = false;      // the library's routines are called far (the models with more than one code segment)
    int pops = 0;                   // the bytes of arguments it takes off the stack itself (pascal, stdcall)
    bool saves_si_di = true;
    Entry entry = Entry::Usual;
    std::uint16_t keeps = 0;        // the registers (a bit for each Reg) it leaves as they were beside SI, DI and BP
    std::int8_t gives_low = -1;     // the registers its result is in when they are not AX and DX:AX
    std::int8_t gives_high = -1;
    bool keeps_frame = false;       // /Gw: BP is set up even when nothing is reached through it
    bool load_ds = false;           // _loadds: DS is set to `data_segment`
    bool loses_sp = false;          // it calls one that may take another number of bytes off the stack than it was given
    bool moves_stack = false;       // it calls _alloca, which copies what is kept on the stack to a lower place: BP must find the return address
    bool windows_entry = false;     // /Gw: a far function's entry for Windows: its frame is marked, and DS is kept above the variables
    bool takes_ds = true;           // ... and set from AX, which the caller or Windows itself has put it in
    // Windows 1's own programs: the routine that makes the function's frame and takes it down (helper_frame.hpp); 0: none
    SymbolId frame_helper = 0;
    // /GA, /GD, /GEx: an exported function's entry: DS is set to what AX is given first.
    enum class DsFrom : std::uint8_t { Nothing, Ds, DataGroup, Stack };
    DsFrom ds_from = DsFrom::Nothing;
    bool marked = false;            // /GEm, /Gq: BP is odd where it is pushed, which says that the caller is far
    SymbolId data_segment = 0;
    SymbolId stack_check = 0;       // the routine that makes room for the variables and checks that there is some (without /Gs); 0: none
    bool check_by_cx = false;       // ... it is given the size in CX, not in AX: a _fastcall function's
    bool quick = false;             // without optimization (quick.hpp)
    bool favour_size = false;
    bool shortest = false;          // shorter than Microsoft C 8 makes it, where that does the same: for the C of rebuilt modules
    bool reads_pointers_once = false;   // `p->q` is not read again after a store to a global: Microsoft C 8 does so with /Oe, and is wrong where that store changes it
    bool uses_originals = false;    // variables that copy a parameter or an address give way to it (originals.hpp)
    bool originals_differ = false;  // ... and without that, one could have
    bool steps_pointers = true;     // arrays in loops are reached through pointers that move along (step_pointers.hpp) ...
    bool has_stepped = false;       // ... and one was
    std::size_t looked_at = 0;      // the instructions of every version made of it
    bool in_small_steps = false;    // each value is worked out by itself and waits in the frame (small_steps.hpp)
    std::uint32_t chains = 0;       // which chains of tests of one value become a switch, a bit for each (rebuilt_switches.hpp)
    int chains_found = 0;           // ... and how many there were
    int processor = 2;              // 80286: 2, 80386: 3
    bool floating_stack = false;    // SS is not DS
    FloatCode floats = FloatCode::Emulated;
    std::function<SymbolId(const std::string&)> library_name;   // a name of the C library, for floating point
    std::deque<Node> pool;          // what the tree is made of

    Node* make(Op op, Type type) {
        Node& e = pool.emplace_back();
        e.op = op;
        e.type = type;
        return &e;
    }
    Node* constant(Type type, std::int32_t value) {
        Node* e = make(Op::Constant, type);
        e->value = value;
        return e;
    }
};

}  // namespace cb::build::codegen16
