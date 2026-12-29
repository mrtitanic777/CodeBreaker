// Debug information of CodeBreaker's 32-bit generator, put into the object file: the front end's own_debug_386.cpp makes it.
#pragma once

#include <cstddef>
#include <string>
#include <utility>
#include <vector>

struct BackRun;

struct own_lines {
    unsigned first = 0, last = 0;                                 // of the function's text
    std::vector<std::pair<unsigned, unsigned>> lines;             // from the function's start; the line
};
// After write_own_code: `size` bytes of code at `start` of its section.
void write_own_lines( BackRun& back, void* function, unsigned start, std::size_t size, const own_lines& lines );

struct own_debug {
    struct place {                                                // 4 bytes of offset and 2 of section
        std::size_t at = 0;
        void* symbol = nullptr;
    };
    std::string symbols, types;                                   // .debug$S and .debug$T
    std::vector<place> places;                                    // in the symbols, in order
};
void write_own_debug( BackRun& back, const own_debug& debug );
// What a place's symbol is, for one of the front end's; asked while that one is there.
void* own_debug_symbol( BackRun& back, void* symbol );
