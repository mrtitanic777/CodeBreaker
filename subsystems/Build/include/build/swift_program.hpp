// build/swift_program.hpp -- a Swift program built into a Windows program (32-bit, a console one) with CodeBreaker's own tools alone:
// its Swift front end, its C compiler and its linker. No Swift, Visual Studio or toolchain folder is needed.
//
//     const swift::Built b = swift::build({{text, "main.swift"}}, "hello.exe");
//     if (!b.ok) cb::err("{}", b.log);
#pragma once

#include <filesystem>
#include <string>
#include <vector>

#include "translate/frontends/swift/program.hpp"

namespace cb::build::swift {

using translate::frontends::swift::LowerOptions;
using translate::frontends::swift::SourceText;

struct Built {
    bool ok = false;
    std::string log;   // what the Swift front end, the C compiler or the linker said against it
};

bool available();   // whether this program has the C compiler and the linker in it
bool runs_here();   // and whether what it builds runs on this computer
Built build(const std::vector<SourceText>& sources, const std::filesystem::path& exe, const LowerOptions& options = {});

}  // namespace cb::build::swift
