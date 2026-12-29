// Floating numbers of 10 bytes, as the 8087 keeps them: the host has no type for them that every compiler agrees on.
#pragma once

#include <array>
#include <cstdint>
#include <string_view>

namespace cb::build::codegen16 {

using Extended = std::array<std::uint8_t, 10>;

// The number written in decimal ("-12.5e-3"), rounded to the nearest one there is.
Extended extended_of(std::string_view decimal);
// The same number.
Extended extended_of(double value);

}  // namespace cb::build::codegen16
