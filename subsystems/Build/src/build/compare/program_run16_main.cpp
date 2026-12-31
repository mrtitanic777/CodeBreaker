// cb_run16 PROGRAM FOLDER [WORD...]: a 16-bit program for DOS or Windows, run in CodeBreaker's emulator. Its files are those of FOLDER; what it writes is written, and it ends as the program ends.
#include <cstddef>
#include <cstdio>
#include <exception>
#include <filesystem>
#include <string>

#include "build/compare/program_run16.hpp"

int main(int count, char** words) {
    if (count < 3) {
        std::fprintf(stderr, "cb_run16 PROGRAM FOLDER [WORD...]\n");
        return 2;
    }
    std::string line;
    for (int i = 3; i < count; ++i) {
        const std::string word = words[i];
        line += (line.empty() ? "" : " ") + (word.find(' ') != std::string::npos ? '"' + word + '"' : word);
    }
    try {
        const cb::build::compare::ProgramRun16 run = cb::build::compare::run_program16(words[1], line, words[2]);
        for (std::size_t i = 0; i < run.out.size(); ++i)   // (the ends of DOS's lines are written as this system's)
            if (run.out[i] != '\r' || i + 1 == run.out.size() || run.out[i + 1] != '\n') std::fputc(run.out[i], stdout);
        if (run.failed.empty()) return run.exit_code;
        std::fprintf(stderr, "%s did not come to its end: %s\n", words[1], run.failed.c_str());
    } catch (const std::exception& e) {
        std::fprintf(stderr, "%s\n", e.what());
    }
    return 255;
}
