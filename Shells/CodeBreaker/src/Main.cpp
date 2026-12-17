// CodeBreaker.exe: hands its arguments to the shell.
#include "Shell.hpp"

#include <iostream>
#include <string>
#include <vector>

int main(int argumentCount, char** arguments) {
    std::vector<std::string> words(arguments + 1, arguments + argumentCount);
    return Shell::RunShell(words, std::cout, std::cerr);
}
