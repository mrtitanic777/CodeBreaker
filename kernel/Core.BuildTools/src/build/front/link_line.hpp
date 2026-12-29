#pragma once
// The command line of Microsoft's LINK itself, as makefiles call it: what it says goes the way of a link that cl starts.
#include <string>
#include <string_view>
#include <vector>

#include "build/front/command_line.hpp"
#include "build/front/preprocessor.hpp"

namespace cb::build::front {

// 32 bits: files and options in any order. 16 bits: objects,program,map,libraries,definitions; each field may end the line of a response
// file (@NAME), a + at its end goes on with it, and a ; ends everything. `before`: what the variable LINK says.
CommandLine parse_link_line(const std::vector<std::string>& arguments, Machine machine, const ReadFile& read, std::string_view before = {});

// The words of a text, a response file's or a variable's; "..." is one.
std::vector<std::string> words_of(std::string_view text);

}  // namespace cb::build::front
