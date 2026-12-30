// #pragma pointers_to_members and #pragma vtordisp: how a pointer to a member is made when that does not follow from
// the class alone, and whether a virtual base has the word before it that says how far it has moved.
#include <algorithm>
#include <array>
#include <format>
#include <optional>

#include "build/front/cplusplus/class_layout.hpp"
#include "build/front/cplusplus/class_members.hpp"
#include "build/front/cplusplus/cplusplus.hpp"
#include "build/front/cplusplus/representations.hpp"

namespace cb::build::front::cplusplus {

namespace {

const char* word_of(Inheritance how) {
    return how == Inheritance::Single     ? "single_inheritance"
           : how == Inheritance::Multiple ? "multiple_inheritance"
                                          : "virtual_inheritance";
}

// What the pragma's words ask for; nothing: words it does not have.
std::optional<MemberPointers> asked_for(std::span<const std::string> words) {
    struct Named {
        std::string_view word;
        MemberPointers form;
    };
    static constexpr std::array kForms{Named{"single_inheritance", MemberPointers::Single},
                                       Named{"multiple_inheritance", MemberPointers::Multiple},
                                       Named{"virtual_inheritance", MemberPointers::Any}};
    if (words.empty()) return std::nullopt;
    if (words[0] == "best_case") return words.size() == 1 ? std::optional(MemberPointers::OfClass) : std::nullopt;
    const bool is_general = words[0] == "full_generality";
    if (words.size() > (is_general ? 2u : 1u)) return std::nullopt;
    if (is_general && words.size() == 1) return MemberPointers::Any;
    const auto found = std::ranges::find(kForms, words.back(), &Named::word);
    return found != kForms.end() ? std::optional(found->form) : std::nullopt;
}

} // namespace

bool read_pointers_to_members(Unit& unit, std::span<const std::string> words, Position at) {
    const std::optional<MemberPointers> form = asked_for(words);
    if (!form) return false;
    // (each half may be left out)
    if (*form != MemberPointers::OfClass && words.size() == 1) {
        const char* const is = *form == MemberPointers::Single     ? "single_inheritance"
                               : *form == MemberPointers::Multiple ? "multiple_inheritance"
                                                                   : "virtual_inheritance";
        unit.diagnostics.warning(at, 4158, 1,
                                 std::format("assuming #pragma pointers_to_members(full_generality, {})", is));
    }
    // (once a pragma has said it, no other may say something else; it may differ from the command line)
    if (unit.member_pointers_are_said && unit.types.member_pointers() != *form) {
        unit.diagnostics.error(at, 2285,
                               "pointers to members representation has already been determined - pragma ignored");
        return true;
    }
    unit.types.set_member_pointers(*form);
    unit.member_pointers_are_said = true;
    return true;
}

bool read_vtordisp(Unit& unit, std::span<const std::string> words) {
    if (words.size() > 1) return false;
    if (!words.empty() && words[0] != "on" && words[0] != "off") return false;
    unit.has_displacements = words.empty() ? unit.target.has_displacements() : words[0] == "on";
    return true;
}

// What was said of a class before, by a word or by the pragma, has to fit what its bases need.
void Cplusplus::check_member_pointers(const ClassDeclaration& c, Position at) {
    if (!c.inheritance_is_said || c.inheritance == Inheritance::Unspecified) return;
    const Inheritance needed = inheritance_of(c);
    if (unit_.types.member_pointers() == MemberPointers::OfClass && c.inheritance != needed) {
        unit_.diagnostics.error(
            at, 2292,
            std::format("'{}': best case inheritance representation: '{}' declared but '{}' required", text_of_class(c),
                        word_of(c.inheritance), word_of(needed)));
    } else if (c.inheritance < needed) {
        unit_.diagnostics.error(
            at, 2287,
            std::format("'{}': inheritance representation: '{}' is less general than the required '{}'",
                        text_of_class(c), word_of(c.inheritance), word_of(needed)));
    }
}

// The classes whose form was fixed by the pragma or the command line since the last time.
void Cplusplus::check_member_pointers(Position at) {
    for (const ClassDeclaration* const c : unit_.types.take_settled())
        if (c->is_defined) check_member_pointers(*c, at);
}

} // namespace cb::build::front::cplusplus
