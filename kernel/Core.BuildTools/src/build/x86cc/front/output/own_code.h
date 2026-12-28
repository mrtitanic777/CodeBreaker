// CodeBreaker's own 16-bit code generator (build/codegen16) for the functions it knows how to do.
#pragma once

struct FrontRun;

// The function starting at this statement made by it, and its last statement; null when it does not take the function.
TREEPTR generate_own_code( FrontRun& front, TREEPTR function );
