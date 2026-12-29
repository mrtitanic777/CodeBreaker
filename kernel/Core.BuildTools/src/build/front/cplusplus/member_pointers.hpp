// Pointers to members: what they hold, as Visual C++ 1.52c, 2.0 and 4.0 have it.
//
//     a member     offset | offset, entry | offset, table, entry
//     a function   address | address, offset | address, offset, entry | address, offset, table, entry
//
// How many words there are hangs on the bases of the class the pointer is of (ClassDeclaration::inheritance): one is
// enough for a class whose bases are all at its start, two when `this` may have to be moved, one more says which
// virtual base the member is in. The longest form is that of a class nothing is known of (/vmg). The entry counts bytes
// in the table of virtual bases; a virtual function's address is that of a piece of code that calls it through the
// table.
#pragma once

#include <cstdint>
#include <optional>
#include <vector>

#include "build/front/cplusplus/class_layout.hpp"

namespace cb::build::front::cplusplus {

// All but a function's address. With virtual bases the offset is from the virtual base's start, or, for entry 0, from
// the start of the class whose member the table's pointer is; in the longest form entry 0 says that there is none and
// the offset is from the object's start.
struct MemberPointerValue {
    std::int32_t offset = 0;
    std::int32_t table = 0; // where the pointer to the table is; only in the longest form
    std::int32_t entry = 0;
    bool operator==(const MemberPointerValue&) const = default;
};
// The words of a form in their order.
std::vector<std::int32_t> words_of(const MemberPointerValue& value, Inheritance form, bool of_function);

// 0 for a function. For a member -1 in the last word, but 0 where only the offset is kept and no member can have it,
// because the pointer to the virtual functions is there.
MemberPointerValue null_member_pointer(const ClassDeclaration* c, Inheritance form, bool of_function);

// Where a base class is in an object. It is there once.
Place place_of_base(const ClassDeclaration& c, const ClassDeclaration& base);

// `&C::m`: a member that is at `offset` in `owner`, which is `c` or a base of it.
MemberPointerValue pointer_to_member(const ClassDeclaration& c, const ClassDeclaration& owner, std::uint32_t offset,
                                     Inheritance form, const Target& target);
MemberPointerValue pointer_to_member(const ClassDeclaration& c, const FunctionDeclaration& function, Inheritance form,
                                     const Target& target);
// How far into the table a virtual function's address is, for the code that calls it (decorated::virtual_call_name).
std::optional<std::uint32_t> virtual_call_offset(const FunctionDeclaration& function, const Target& target);

// From a pointer to a base's member to one of the class's. For each entry the one may have, what the other gets.
struct MemberPointerChange {
    std::int32_t entry = 0;
    MemberPointerValue becomes; // its offset is added
};
std::vector<MemberPointerChange> change_member_pointer(const ClassDeclaration& base, Inheritance base_form,
                                                       const ClassDeclaration& c, Inheritance form,
                                                       const Target& target);

} // namespace cb::build::front::cplusplus
