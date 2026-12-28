// CodeBreaker's own code generators for the functions they know how to do: 16-bit (own_code.cpp, build/codegen16) and 32-bit (own_code_386.cpp,
// build/codegen32).
#pragma once

struct FrontRun;

// The function starting at this statement made by it, and its last statement; null when it does not take the function.
TREEPTR generate_own_code( FrontRun& front, TREEPTR function );
