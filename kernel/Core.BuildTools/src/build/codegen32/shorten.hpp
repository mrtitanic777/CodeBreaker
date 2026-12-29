// The code of whole.hpp made shorter: what it keeps in the frame gets registers, by the passes of the optimizing generator.
#pragma once

#include <optional>
#include <string>
#include <vector>

#include "build/codegen32/unit.hpp"

namespace cb::build::codegen32 {

// A function's body as whole.cpp makes it: EAX, ECX, EDX and EBX hold values, ESI and EDI only what a copy needs, and the frame is named from EBP.
struct FramedCode {
    struct Place {
        int at = 0, size = 0;       // from EBP
        bool parameter = false;
        Reg passed = kNoReg;        // the register it arrives in
    };
    std::vector<Ins> code;          // a memory operand's `local`: the number of its place, or -1 where its address says it
    std::vector<Place> places;
    int labels = 0;
    RegSet result = 0;              // the registers the result is in
    int pops = 0;
};

// The whole code, with its way in and out, ready to be encoded; `made.labels` is counted on. Nothing: it has something this does not know.
std::optional<std::vector<Ins>> shorten(FramedCode& made, std::string* steps);

// Shorter ways to say it that Microsoft's compiler does not use: before the frame is laid out, and when all is in its place.
void test_in_memory(Unit& u);
void say_shorter(std::vector<Ins>& code);

}  // namespace cb::build::codegen32
