// What the files of the routines share (build/library_routines32.hpp): one routine, and the lists each file has.
#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace cb::build::library_routines32 {

struct Routine {
    std::string_view name;
    std::vector<std::string_view> calls;   // other routines, and what the system's libraries have (_RtlUnwind@16)
    std::string code;                      // for CodeBreaker's assembler, whichever form the object has
    bool is_data = false;                  // it can be changed: not among the code
};

// Exceptions of C++ (library_routines32_exceptions.cpp).
std::vector<Routine> exception_routines();

// The mathematics (library_routines32_math.cpp).
std::vector<Routine> math_routines();

}  // namespace cb::build::library_routines32
