// toolchain/x86asm/driver.hpp -- one run of the assembler, inside the kernel. The rest of CodeBreaker calls x86asm.hpp (Toolchain).
#pragma once

#include "toolchain/x86asm/request.hpp"

namespace cb::build::x86asm {

// Run NASM's driver (asm/nasm.c) over `request`. `text_crlf`: text-mode output (the listing, a map file, a text format, the
// messages) is written with "\r\n" line ends, as the reference nasm.exe wrote on Windows; false leaves "\n".
RunResult run_engine(const Request& request, bool text_crlf);

}  // namespace cb::build::x86asm
