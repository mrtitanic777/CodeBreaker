// What is found in classes and their bases, and the members a class gets when nobody writes them.
#pragma once

#include <optional>
#include <string>
#include <vector>

#include "build/front/arena.hpp"
#include "build/front/declarations.hpp"
#include "build/front/unit.hpp"

namespace cb::build::front::cplusplus {

// Functions without a name like others are in their scope under one that no source can have.
Name constructor_name(Arena& arena);
Name destructor_name(Arena& arena);
Name conversion_name(Arena& arena); // (all conversion functions of a class)
Name operator_name(Arena& arena, Operator op);

ClassDeclaration* class_of(const Type* type); // null: no class
inline ClassDeclaration* class_of(QualifiedType type) {
    return class_of(type.type);
}
std::string text_of_class(const ClassDeclaration& c); // as diagnostics write it: N::A

// One more function of a name that may be there already.
void add_function(Arena& arena, Scope& scope, Declaration* function);
// The functions a declaration stands for: one, several or, when it is something else, none.
std::vector<FunctionDeclaration*> functions_of(const Declaration* declaration);

struct FoundMember {
    Declaration* declaration = nullptr;
    const ClassDeclaration* in = nullptr; // the class it is a member of
    bool is_ambiguous = false;
};
// A name in a class or, when it has none, in its bases. A name in a base that is hidden on every way to it is not
// found.
FoundMember find_member(const ClassDeclaration& c, Name name);

bool is_base(const ClassDeclaration& base, const ClassDeclaration& c); // (not of itself)
// The classes on the way from c to a base, both ends included; empty: it is no base. `is_ambiguous`: it is there twice.
struct WayToBase {
    std::vector<const ClassDeclaration*> path;
    bool is_ambiguous = false;
    bool is_accessible = true; // from outside: no private or protected base on the way
};
WayToBase way_to_base(const ClassDeclaration& c, const ClassDeclaration& base);

// The functions a class is given when it is complete. They stand among its members as others do; a body is made only
// when one is used.
void declare_missing_members(Unit& unit, ClassDeclaration& c);

// A member function that does nothing but what copying bytes does, or, for a constructor or destructor, nothing at all.
bool is_trivial(const FunctionDeclaration& f);

FunctionDeclaration* destructor_of(const ClassDeclaration& c); // null: nothing has to be done
// A constructor that can be called without arguments. Null with `is_missing` false: nothing has to be done.
FunctionDeclaration* default_constructor_of(const ClassDeclaration& c, bool& is_missing);
FunctionDeclaration* copy_constructor_of(const ClassDeclaration& c); // (is_trivial says whether bytes are enough)
bool is_more_than_bytes(const ClassDeclaration& c); // it has to be copied or destroyed by functions of its own
FunctionDeclaration* assignment_of(const ClassDeclaration& c);       // its operator = from another object of it
bool is_copy_constructor(const FunctionDeclaration& f);

// Whether an object of the class can only be made and copied by functions, so that one that is a result is put where
// the caller says.
bool is_plain(const ClassDeclaration& c);

// The way from an object of the class to a field of it: through the unions and structs without a name around it, the
// field last. (Just the field when it is not in the class.)
std::vector<FieldDeclaration*> way_to_field(const ClassDeclaration& c, FieldDeclaration& f);

// Whether a const part or a reference in it has to be given its value, and no constructor is written that could.
bool needs_first_values(const ClassDeclaration& c);

} // namespace cb::build::front::cplusplus
