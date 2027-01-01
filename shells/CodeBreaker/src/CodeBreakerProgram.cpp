// RunCodeBreaker: the one program. The app's commands (decompile, build, check ...) and the shell's own, over the
// kernel (open, list, namespace ...), are one command table; with no command it is the window.
#include "CodeBreakerProgram.hpp"
#include "Shell.hpp"

#include "app/program.hpp"

#include <iostream>
#include <span>
#include <string>
#include <vector>

int RunCodeBreaker(int argumentCount, char** arguments) {
    return cb::app::run_program(argumentCount, arguments, [](cb::app::CommandTable& table) {
        for (const char* name : Shell::Commands) {
            table.set(name, [name](std::span<const std::string> rest) {
                std::vector<std::string> words{name};
                words.insert(words.end(), rest.begin(), rest.end());
                const int code = Shell::RunShell(words, std::cout, std::cerr);
                std::cout.flush();
                return code;
            });
        }
    });
}
