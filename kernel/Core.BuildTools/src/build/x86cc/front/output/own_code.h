// CodeBreaker's own code generators for the functions they know how to do: 16-bit (own_code.cpp, build/codegen16) and 32-bit (own_code_386.cpp,
// build/codegen32).
#pragma once

struct FrontRun;

// The function starting at this statement made by it, and its last statement; null when it does not take the function.
TREEPTR generate_own_code( FrontRun& front, TREEPTR function );
// (i86) Whether the file defines a function that gives back a record: its storage for that is among the variables without a first value, and their segment must be known before any code.
bool own_code_gives_records( FrontRun& front );
// (386) What _MSC_VER says, while macros are there; 900 when it is not defined.
int microsoft_version( FrontRun& front );
// (386) By the generator that takes every function of Microsoft's 32-bit C (build/codegen32/whole.hpp); throws what it does not take.
TREEPTR generate_whole_code( FrontRun& front, SYM_HANDLE function, TREEPTR tree );
// Whether one of the CB_OWN_CODE_ variables is on: set, and not to 0 (docs/reference/environment.md).
bool own_code_flag( FrontRun& front, const char* name );
