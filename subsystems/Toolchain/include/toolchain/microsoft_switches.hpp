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

}  // namespace cb::toolchain
