// What numbers, characters and texts of a source stand for.
#pragma once

#include <cstdint>
#include <string>
#include <string_view>

#include "build/front/real.hpp"
#include "build/front/types.hpp"
#include "build/front/unit.hpp"

namespace cb::build::front {

struct Number {
    TypeKind type = TypeKind::Int;      // Int ... UnsignedInt64, Float ... LongDouble; Error: it was reported
    std::uint64_t integer = 0;
    Real floating;

    bool is_floating() const { return type == TypeKind::Float || type == TypeKind::Double || type == TypeKind::LongDouble; }
};
Number read_number(Unit& unit, std::string_view text, Position at);

struct Characters {
    std::string bytes;                  // of a wide one, two bytes for each; without a 0 at the end
    bool is_wide = false;
};
// "abc", L"abc", 'a': the escapes replaced.
Characters read_characters(Unit& unit, std::string_view text, Position at);

// The value of a character constant, extended as an int is.
std::int64_t value_of(Unit& unit, const Characters& c, Position at);

}  // namespace cb::build::front
