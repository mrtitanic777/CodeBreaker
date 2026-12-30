// A function on its way from the tree to the processor's instructions.
#pragma once

#include <vector>

#include "build/codegen16/tree.hpp"
#include "build/codegen32/machine.hpp"

namespace cb::build::codegen32 {

using codegen16::Function;
using codegen16::Node;
using codegen16::Op;
using codegen16::Type;

// A value waiting for a register.
struct Value {
    int name = -1;          // a variable as it is: the number of its name; -1: a value that was worked out
    int local = -1;         // it is the variable `local`, which may have more than one
    bool no_spill = false;  // it was made to take a value to or from memory
    int variable = -1;      // for a debugger: what the slot of this number stands for is here, and not in the slot
};

// A place on the stack: the function's locals first, by their numbers, then those made here.
struct Slot {
    int size = 4;
    bool parameter = false;
    int offset = 0;         // a parameter: after the return address; else, when `placed`, in the frame
    bool is_array = false;
    bool stays = false;     // it has room though nothing names it
    bool is_fixed = false;  // `offset` says where it is, from EBP
    bool has_room = false;  // it has a place in the frame
    bool is_spill = false;  // of a value that found no register: only ever loaded and stored whole
};

struct Unit {
    std::vector<Ins> code;
    std::vector<Value> values;      // of the register kFirstVirtual + n
    std::vector<Slot> slots;
    int labels = 0;
    bool favour_size = false;
    bool shortest = false;  // shorter than Microsoft's compiler makes it
    bool calls = false;
    bool framed = false;    // EBP points at the frame
    bool asks_frame = false;        // ... if anything on the stack is named, and never holds a value (/Oy-)
    bool keeps_frame = false;       // EBP is the frame's whatever is done: a function with exceptions
    bool loads_may_fault = false;   // ... and one of them may be handled: such a load is made though nothing wants it, and does not change places with a store
    std::vector<int> ways_in;       // labels that are come to from outside, with no register but EBP as it was
    struct Kept {           // for a debugger: the register, or the slot, a variable (Value::variable) was given in some of the code
        int variable = -1;
        Reg reg = kNoReg;
        int slot = -1;
    };
    std::vector<Kept> kept;
    RegSet saved = 0;       // the registers kept for the caller, but EBP as the frame's
    SymbolId check_stack = 0;       // _chkstk, for a frame of more than a page
    int room = 0;           // the bytes of the slots, when they are laid out from ESP
    int entry = 0;          // the bytes on the stack below the return address between statements

    Reg make(Value v = {}) {
        values.push_back(v);
        return kFirstVirtual + static_cast<Reg>(values.size()) - 1;
    }
    Value& value(Reg r) { return values[r - kFirstVirtual]; }
    const Value& value(Reg r) const { return values[r - kFirstVirtual]; }
};

// The operand registers of an instruction, those of its addresses too.
template <class F>
void each_register(Ins& i, F&& f) {
    for (Operand* o : {&i.a, &i.b, &i.c}) {
        if (o->is_register()) f(o->reg);
        if (o->is_memory()) {
            if (o->base != kNoReg) f(o->base);
            if (o->index != kNoReg) f(o->index);
        }
    }
}

}  // namespace cb::build::codegen32
