// The names a function's code uses, as Open Watcom's back end knows them: what the front end gives (front/output/own_code_386.cpp) and the object
// file's writer takes (codegen/object/own_object_386.cpp).
#pragma once

#include <vector>

#include "build/codegen16/codegen16.hpp"

struct bck_info;
struct BackRun;

namespace cb::build::codegen32 {

struct ObjectName {
    enum class Kind : unsigned char { Symbol, Text, Thread };      // (Thread: a symbol's place in the thread's data)
    Kind kind = Kind::Symbol;
    void* symbol = nullptr;       // Symbol: the front end's handle
    bck_info* label = nullptr;    // Text: a string's
    int segment = 0;              // Text: its segment
};

}  // namespace cb::build::codegen32

// The function's code put into the object file. `names[n]` is SymbolId n + 1.
// Gives where in its section it is.
unsigned write_own_code(BackRun& back, void* function, const cb::build::codegen16::MachineCode& code, const std::vector<cb::build::codegen32::ObjectName>& names);
