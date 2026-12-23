// app/program.hpp -- what CodeBreaker.exe does from its first line to its exit code: Shells/CodeBreaker/src/Main.cpp calls it.
#pragma once

#include <functional>

#include "app/commands.hpp"

namespace cb::app {

// Runs one command line, or a worker's share when the program started itself as a worker, or the window with no command.
// `add_commands` registers the commands that are not this library's own: the shell's, over the kernel.
int run_program(int argc, char** argv, const std::function<void(CommandTable&)>& add_commands);

} // namespace cb::app
