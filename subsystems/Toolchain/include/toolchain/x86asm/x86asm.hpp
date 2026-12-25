// toolchain/x86asm/x86asm.hpp -- CodeBreaker's own x86 assembler (docs/design/compiler-tools.md, "x86asm: the assembler"): what the rest of CodeBreaker calls.
//
//     x86asm::Request r;
//     r.args = {"-f", "bin", "-o", "lz32.dll", "lz32.dll.asm"};      // NASM's command line (see `codebreaker nasm`)
//     r.files["lz32.dll.asm"] = source;                              // the files the run may read, by the name it uses
//     x86asm::Result out = x86asm::assemble(r);
//     if (out.exit == 0) image = out.files.at("lz32.dll");          // and the map, the listing ... by the names asked for
//
// Everything is in memory: the run reads only `files` (and, where `read` is set, what it returns for other names: an
// %include of a file on disk) and writes only into `Result::files`. It behaves as NASM 3.02 with CodeBreaker's MASM mode
// (`--masm`) did for the same command line: the same bytes, the same messages, the same exit code. Runs share nothing:
// any number may run at once.
// The assembler itself is the kernel's (kernel/Core.Assembler); these functions call it (BdAssembleSource, CbBuild.h).
#pragma once

#include <map>
#include <string>

#include "toolchain/x86asm/request.hpp"

namespace cb::build::x86asm {

struct Result {
    int exit = 0;                                        // NASM's exit code: 0 assembled, 1 errors, 2+ fatal
    std::map<std::string, Bytes> files;                  // every file written, by the name the run was given for it
                                                         // (`-o x.obj` -> "x.obj"): the output, the listing, the map ...
    std::string messages;                                // what NASM wrote to stderr (and stdout), in its words
};

Result assemble(const Request& request);

// The same run with the streams kept apart (`codebreaker nasm` uses it). `text_crlf`: text-mode output (the listing, a map file, a
// text format, the messages) has "\r\n" line ends, as the reference nasm.exe wrote on Windows; false leaves "\n".
RunResult run(const Request& request, bool text_crlf = true);

}  // namespace cb::build::x86asm
