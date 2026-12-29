// CodeView 4 debug information (/Z7, /Zi) and line numbers (/Zd) for the 32-bit code of CodeBreaker's own generators.
#pragma once

#include "own_debug.h"

struct FrontRun;

struct own_debug_function {
    struct local {
        void* symbol = nullptr;
        int offset = 0;                      // from EBP
    };
    void* symbol = nullptr;
    unsigned start = 0;                      // in its section
    std::size_t size = 0, body = 0, end = 0;       // of the code; where its prologue ends, where its epilogue begins
    std::vector<local> locals;
    std::vector<void*> statics;              // the static variables it names
    own_lines lines;
};
void add_own_debug( FrontRun& front, const own_debug_function& function );
// After the last function.
void write_own_debug_386( FrontRun& front );
