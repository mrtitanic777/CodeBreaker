// What C says where pointers meet that do not lead to the same: assigned, passed on, given back, compared, or chosen between.
// What Microsoft's compilers say of which types was measured with 1.52c, 2.0 and 4.0.
#pragma once

#include <cstdint>
#include <string>
#include <string_view>

#include "build/front/tree.hpp"
#include "build/front/unit.hpp"

namespace cb::build::front {

// A type as those compilers write it in what they say of C: 'int ', 'char ** ', 'int (__cdecl *)(int )'.
std::string text_of_c(const Unit& unit, QualifiedType type);
// The type of an expression, as they name it there.
QualifiedType shown_type(const Unit& unit, const Expression* e);

class Mismatches {
public:
    explicit Mismatches(Unit& unit) : unit_(unit) {}

    enum class Use : std::uint8_t { Converted, Compared, Ordered };     // Ordered: by < <= > >=
    // What Microsoft's compilers add behind what they say of an argument.
    enum class Added : std::uint8_t { Nothing, DifferentTypes, PointerMismatch };

    // Two pointers. `to` is what the other is made, or the left one of two.
    Added of_pointers(QualifiedType to, QualifiedType from, std::string_view place, Position at, Use use) const;
    // A pointer and a number.
    void of_levels(QualifiedType to, QualifiedType from, std::string_view place, Position at) const;

private:
    enum class Found : std::uint8_t { Same, Slight, Subscripts, Levels, Types };
    struct Seen {
        bool drops_const = false, drops_volatile = false, other_parameters = false, other_attributes = false;
    };
    Found look(QualifiedType to, QualifiedType from, bool is_first, Seen& seen, Position at) const;
    Found look_at_functions(const FunctionType& to, const FunctionType& from, Seen& seen, Position at) const;
    void say(Found found, QualifiedType to, QualifiedType from, std::string_view place, Position at) const;

    Unit& unit_;
};

}  // namespace cb::build::front
