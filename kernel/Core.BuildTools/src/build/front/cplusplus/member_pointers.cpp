#include "build/front/cplusplus/member_pointers.hpp"

#include <algorithm>

namespace cb::build::front::cplusplus {
namespace {

std::int32_t entry_of(const ClassDeclaration& c, const ClassDeclaration& virtual_base, const Target& target) {
    const auto found = std::ranges::find(c.virtual_bases, &virtual_base, &VirtualBasePlace::type);
    return static_cast<std::int32_t>(found - c.virtual_bases.begin() + 1) * target.int_size();
}

MemberPointerValue value_at(const ClassDeclaration& c, const Place& place, Inheritance form, const Target& target) {
    const auto offset = static_cast<std::int32_t>(place.offset);
    if (form != Inheritance::Virtual && place.in == nullptr) return {offset, 0, 0};
    const VirtualBasePointer pointer = virtual_base_pointer(c).value_or(VirtualBasePointer{});
    if (place.in == nullptr) return {offset - static_cast<std::int32_t>(pointer.start), 0, 0};
    return {offset, static_cast<std::int32_t>(pointer.offset), entry_of(c, *place.in, target)};
}

// A place in a base, seen from the class.
Place from_outside(const Place& base, const Place& in_base) {
    return in_base.in != nullptr ? in_base : Place{base.in, base.offset + in_base.offset};
}

} // namespace

std::vector<std::int32_t> words_of(const MemberPointerValue& value, Inheritance form, bool of_function) {
    switch (form) {
    case Inheritance::Single: return of_function ? std::vector<std::int32_t>{} : std::vector{value.offset};
    case Inheritance::Multiple: return {value.offset};
    case Inheritance::Virtual: return {value.offset, value.entry};
    case Inheritance::Unspecified: return {value.offset, value.table, value.entry};
    }
    return {};
}

MemberPointerValue null_member_pointer(const ClassDeclaration* c, Inheritance form, bool of_function) {
    // (of functions the address alone says it; the last word is as Visual C++ writes it)
    if (form == Inheritance::Unspecified || (form == Inheritance::Virtual && !of_function)) return {0, 0, -1};
    if (of_function) return {};
    const bool begins_with_table = c != nullptr && std::ranges::any_of(parts_of(*c), [](const BasePart& p) {
                                       return p.offset == 0 && p.in == nullptr && p.type->vtable_pointer == 0;
                                   });
    return {begins_with_table ? 0 : -1, 0, 0};
}

Place place_of_base(const ClassDeclaration& c, const ClassDeclaration& base) {
    for (const BasePart& p : parts_of(c)) {
        if (p.type != &base) continue;
        if (p.in == nullptr) return {nullptr, p.offset};
        const auto place = std::ranges::find(c.virtual_bases, p.in, &VirtualBasePlace::type);
        return {p.in, p.offset - place->offset};
    }
    return {};
}

MemberPointerValue pointer_to_member(const ClassDeclaration& c, const ClassDeclaration& owner, std::uint32_t offset,
                                     Inheritance form, const Target& target) {
    return value_at(c, from_outside(place_of_base(c, owner), Place{nullptr, offset}), form, target);
}

MemberPointerValue pointer_to_member(const ClassDeclaration& c, const FunctionDeclaration& function, Inheritance form,
                                     const Target& target) {
    return value_at(c, from_outside(place_of_base(c, *function.of), this_place(function)), form, target);
}

std::optional<std::uint32_t> virtual_call_offset(const FunctionDeclaration& function, const Target& target) {
    if (!function.is_virtual) return std::nullopt;
    const Distance how = target.of_code(function.function_type()->distance);
    return static_cast<std::uint32_t>(function.vtable_slot * target.pointer_size(how));
}

std::vector<MemberPointerChange> change_member_pointer(const ClassDeclaration& base, Inheritance base_form,
                                                       const ClassDeclaration& c, Inheritance form,
                                                       const Target& target) {
    const Place place = place_of_base(c, base);
    const bool counts_from_table = base_form == Inheritance::Virtual;
    const std::uint32_t start = counts_from_table ? virtual_base_pointer(base).value_or(VirtualBasePointer{}).start : 0;
    std::vector<MemberPointerChange> out{{0, value_at(c, from_outside(place, {nullptr, start}), form, target)}};
    if (base_form == Inheritance::Virtual || base_form == Inheritance::Unspecified)
        for (const VirtualBasePlace& v : base.virtual_bases)
            out.push_back({entry_of(base, *v.type, target), value_at(c, Place{v.type, 0}, form, target)});
    return out;
}

} // namespace cb::build::front::cplusplus
