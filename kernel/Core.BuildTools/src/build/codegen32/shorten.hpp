// The code of whole.hpp made better: what it keeps in the frame gets registers, by the passes of the optimizing generator.
#pragma once

#include <optional>
#include <string>
#include <vector>

#include "build/codegen32/left_over.hpp"
#include "build/codegen32/unit.hpp"

namespace cb::build::codegen32 {

// A function's body as whole.cpp makes it: EAX, ECX, EDX and EBX hold values, ESI and EDI only what a copy needs, and the frame is named from EBP.
struct FramedCode {
    struct Place {
        int at = 0, size = 0;       // from EBP
        LeftOver left_over;         // what a variable stands for that nothing gives a value
        bool parameter = false;
        Reg passed = kNoReg;        // the register it arrives in
        bool is_fixed = false;      // the run-time library knows where it is
        bool is_volatile = false;   // it stays in memory: a volatile variable, one that assembly names, or any where setjmp is called
        bool may_be_caught = false; // a variable that may be a handler's own: the library puts the exception in it
    };
    std::vector<Ins> code;          // a memory operand's `local`: the number of its place, or -1 where its address says it
    std::vector<Place> places;
    // With exceptions, assembly or _alloca: whole.cpp makes the frame. Mop::Return stands where the way out is to be put.
    bool keeps_frame = false;
    bool asks_frame = false;        // it has one, made and taken down as any other (/Oy-)
    bool loads_may_fault = false;
    std::vector<int> ways_in;       // labels that are come to from outside, with no register but EBP as it was
    std::vector<bool> is_handler;   // of each part of the function (Ins::part): it is a handler of C++
    int size = 0;                   // the bytes below EBP that are taken; afterwards: all of them, and `at` of each place says where it is
    int labels = 0;
    RegSet result = 0;              // the registers the result is in
    int pops = 0;
    bool favour_size = true;        // else speed
    bool shortest = true;           // shorter than Microsoft's compiler makes it
    SymbolId check_stack = 0;       // _chkstk
    bool is_large = false;          // afterwards: it was not made, because its frame is more than a page and there was no `check_stack`
    // Afterwards, for a debugger: where each place is, and the stack of a function without EBP.
    std::vector<codegen16::MachineCode::Home> homes;
    std::optional<codegen16::MachineCode::NoFrame> no_frame;
};

// The whole code, with its way in and out unless it keeps its frame, ready to be encoded; `made.labels` is counted on. Nothing: it has something this does not know.
std::optional<std::vector<Ins>> shorten(FramedCode& made, std::string* steps);

// Shorter ways to say it that Microsoft's compiler does not use: before the frame is laid out, and when all is in its place.
void test_in_memory(Unit& u);
void say_shorter(std::vector<Ins>& code);

}  // namespace cb::build::codegen32
