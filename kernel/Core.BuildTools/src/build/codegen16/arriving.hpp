#pragma once
// How a _fastcall function uses the parameters that arrive in registers: Microsoft C 8 leaves some of them there and copies others.

#include <vector>

#include "build/codegen16/tree.hpp"

namespace cb::build::codegen16 {

struct Arriving {
    bool is_returned = false;    // the function gives it back as it is
    bool meets_byte = false;     // a byte of it is compared with a byte in memory, or stored in one
    bool beside_byte = false;    // ... compared with one
    bool with_number = false;    // the word is compared with a number, or asked whether it is 0
    bool has_bytes_read = false;
};

// One for each local. The tree must be as the front end made it: `(char)g` and a `char` are the same once it is simplified.
std::vector<Arriving> uses_of_arriving(const Function& function);

}  // namespace cb::build::codegen16
