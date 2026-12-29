// Where functions and variables are, and what they are called in the object file.
#pragma once

#include <string>

#include "build/front/call_rules.hpp"
#include "build/front/unit.hpp"

namespace cb::build::front {

// _name, NAME of _pascal, @name of _fastcall; of 32 bits also _name@8 and @name@8.
std::string object_name(const Unit& unit, const ValueDeclaration& d);

// How a function of this type is called; `name` is the function's own, when it is known.
Convention convention_of(const Unit& unit, const FunctionType& type, Name name);

// What #pragma aux says of it; a null pointer: nothing.
const CallRules* rules_of(const Unit& unit, const FunctionType& type, Name name);

// The segment a variable was given by #pragma data_seg or _based(_segname("X")); null: it is where such variables go.
// ("_CODE", "_DATA", "_CONST" and "_STACK" are the segments of these kinds.)
Name segment_given(const VariableDeclaration& v);

// Whether 16-bit code reaches the variable by a segment of its own: _far, _huge, in a segment that was given, or too large for DGROUP (/Gt).
bool is_far(const Unit& unit, const VariableDeclaration& v);

}  // namespace cb::build::front
