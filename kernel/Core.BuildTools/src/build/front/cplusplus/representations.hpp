// #pragma pointers_to_members and #pragma vtordisp. False: the words are not among those the pragma has.
#pragma once

#include <span>
#include <string>

#include "build/front/unit.hpp"

namespace cb::build::front::cplusplus {

// (best_case), (full_generality, multiple_inheritance) and so on: for the classes no pointer to a member is made of
// yet.
bool read_pointers_to_members(Unit& unit, std::span<const std::string> words, Position at);

// (on), (off), or (), which is what the command line says: for the classes defined behind it.
bool read_vtordisp(Unit& unit, std::span<const std::string> words);

} // namespace cb::build::front::cplusplus
