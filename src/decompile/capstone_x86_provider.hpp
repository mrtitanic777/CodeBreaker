// decompile/capstone_x86_provider.hpp -- CodeBreaker's own x86 disassembler behind the Capstone API (core/capstone_api.hpp): the
// SLEIGH reader (decompile/engine/sleigh_reader.hh) on x86.sla and x86-64.sla, printing and numbering as Capstone 5 does
// (decompile/engine/capstone_x86.hh). A program's main() installs it once; core cannot reach the decompiler itself.
//
//     cb::decompile::install_capstone_x86();   // then every cs_open(CS_ARCH_X86, ...) reads with CodeBreaker's disassembler
#pragma once

namespace cb::decompile {

void install_capstone_x86();

}  // namespace cb::decompile
