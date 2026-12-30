// build/nmake.hpp -- a makefile worked through as Microsoft's NMAKE does it: what is older than what it depends on is made again.
//
//     nmake::run({"/f", "app.mak", "all"}, nmake::Surroundings::of_this_process());
//
// cl, link, lib, implib, ml, rc and nmake without a folder in front are WinCompiler's own; every other command goes to the system's shell.
#pragma once

#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "build/x86cc/x86cc.hpp"

namespace cb::build::nmake {

struct Surroundings {
    std::filesystem::path folder;
    std::function<std::optional<std::string>(std::string_view name)> variable;     // of the environment
    std::function<void(std::string_view text)> out, err;
    bool shows_at_once = false;                                 // programs write to our own output themselves, not through `out` and `err`
    x86cc::Target target = x86cc::Target::i386;                 // what the own tools make

    static Surroundings of_this_process();
};

// The exit code: 0, 1 (/K, and something could not be made), 2 (an error), 255 (/Q, and something is out of date).
int run(const std::vector<std::string>& arguments, const Surroundings& surroundings);

}  // namespace cb::build::nmake
