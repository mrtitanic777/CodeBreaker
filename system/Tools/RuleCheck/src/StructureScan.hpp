// StructureScan: what an opening brace at namespace or type scope opens, judged from the text before it.
#pragma once

#include <string>

namespace RuleCheck {

enum class BraceKind {
    Namespace,         // namespace name {
    LinkageBlock,      // extern "C" {
    Type,              // class, struct, union or enum
    Function,          // a function body
    InitializerBrace,  // a member's braces in a constructor's initializer list: x_{1}
    Aggregate,         // anything else: an initializer, a lambda assigned to a variable
};

// Classifies the brace that follows `header`; sets `name` to the namespace, type or function name, and `isClass`
// when a type is defined with the keyword class (not struct, union, enum or enum class).
BraceKind ClassifyBrace(const std::string& header, std::string& name, bool& isClass);

// True when `header`, a declaration ending in ';' inside a type, declares a member function.
bool DeclaresMemberFunction(const std::string& header);

}  // namespace RuleCheck
