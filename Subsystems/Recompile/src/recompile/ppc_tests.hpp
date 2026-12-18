// recompile/ppc_tests.hpp -- Xenia's PowerPC instruction tests (and ours), written as C++ by the one recompiler.
//
//     const ppc_tests::Program p = ppc_tests::write({{"instr_add", text, source, listing}}, translate, decode);
//     for (const emit::File& f : p.files) ...     // <test>.cpp for each test, and main.cpp, which runs them all
//
// Each test is a `.s` file (src/recompile/ppc_tests/<group>/<name>.s): labelled functions, each led by `#_ REGISTER_IN r3 1` and
// `#_ MEMORY_IN 10000 00 01 02` lines and followed by `#_ REGISTER_OUT` and `#_ MEMORY_OUT` lines, the inputs and the results
// measured on the console. The caller assembles it (the PowerPC binutils) and hands in its code (the object's .text), its source and
// its listing (objdump's, at 0x100000: the label of each function). Every function of the code (the words from one that is not zero,
// as far as its blocks reach) is written by the function writer (recompile/emit) with every register in the context; main.cpp sets
// each test's inputs, calls it and prints a line, led by the test's label, for every result that differs. A test the translator
// cannot write all of is left out and named.
//
// Nothing here runs a program: the caller assembles, compiles (clang-cl, against ppc_context.h and SIMDe) and runs.
#pragma once

#include <string>
#include <vector>

#include "core/bytes.hpp"
#include "recompile/driver.hpp"
#include "recompile/emit.hpp"

namespace cb::recompile::ppc_tests {

// One assembled test.
struct Test {
    std::string name;       // the file's stem ("instr_add")
    Bytes code;             // its .text, at address 0
    std::string source;     // the .s file
    std::string listing;    // objdump -D --adjust-vma=0x100000 of the object
};

struct Program {
    std::vector<emit::File> files;      // <name>.cpp for each test written, then main.cpp
    std::vector<std::string> left_out;  // tests with a word the translator declines
    std::vector<std::string> log;       // a label with no function, a function with no label ...
};

// The tests as a program (see above). `translate` is asked for every word; `decode` reads the words.
Program write(const std::vector<Test>& tests, const emit::Translator& translate, const driver::WordDecoder& decode);

}  // namespace cb::recompile::ppc_tests
