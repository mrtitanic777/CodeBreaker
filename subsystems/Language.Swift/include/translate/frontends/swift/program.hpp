// translate/frontends/swift/program.hpp -- a Swift program as one C program, and what every such program is built with.
//
//     std::string c = swift::to_c({{text, "main.swift"}});     // cb::ParseError "file:line:column: message" for what does not fit
//
// The C is for a 32-bit x86 compiler and includes "swift/runtime.h"; runtime_c() is the other file of the program (config/swift).
// build/swift_program.hpp makes the .exe.
#pragma once

#include <string>
#include <string_view>
#include <vector>

#include "translate/frontends/swift/lower.hpp"

namespace cb::translate::frontends::swift {

struct SourceText {
    std::string text;
    std::string file;   // the name its errors carry
};
std::string to_c(const std::vector<SourceText>& sources, const LowerOptions& options = {});

std::string_view runtime_h();
std::string_view runtime_c();

}  // namespace cb::translate::frontends::swift
