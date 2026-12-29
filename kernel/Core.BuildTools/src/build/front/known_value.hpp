// The values that are known before the program runs, addresses too: what a variable outside functions may begin with.
#pragma once

#include <cstdint>
#include <optional>

#include "build/front/unit.hpp"

namespace cb::build::front {

struct KnownValue {
    enum class Of : std::uint8_t { Number, Real, Declaration, Text };
    Of of = Of::Number;
    std::int64_t number = 0;                        // Declaration, Text: added to the address
    double real = 0;
    const ValueDeclaration* declaration = nullptr;
    const TextExpression* text = nullptr;
    bool segment_only = false;                      // the address's segment alone

    bool is_address() const { return of == Of::Declaration || of == Of::Text; }
};

std::optional<KnownValue> known_value(const Unit& unit, const Expression* e);

}  // namespace cb::build::front
