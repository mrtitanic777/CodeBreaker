// toolchain/microsoft_switches.hpp -- Microsoft C's switches said to CodeBreaker's 16-bit C compiler (build/x86cc, wcc's own switches).
//
//     compiler_arguments("/AM /G2s /Ox")   ->   -bt=dos -zq ... -zmsc ... -mm -2 -s -obmilr
#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace cb::toolchain {

// The arguments that make the compiler do what Microsoft C/C++ 8.00c does with `microsoft_switches`: the memory model (/A), the
// processor, stack checks and the Windows prologue (/G), the optimizations (/O). Other switches are not mapped.
std::vector<std::string> compiler_arguments(std::string_view microsoft_switches);

// Whether they say that the stack is not in the data segment: /AMw and /AMu, or another model's.
bool has_own_stack_segment(std::string_view microsoft_switches);
// ... whether every function sets DS itself, whatever it was (/A?u).
bool loads_data_segment(std::string_view microsoft_switches);

// The same for CodeBreaker's 32-bit C compiler (wcc386's switches) and Visual C++ 2.0 and later: the default convention (/Gz, /Gr, /Gd), stack checks
// and the optimizations. The object is a COFF one.
std::vector<std::string> compiler_arguments_32(std::string_view microsoft_switches);

}  // namespace cb::toolchain
