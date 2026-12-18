// decompile/capstone_provider.hpp -- CodeBreaker's own disassembler behind the Capstone API (core/capstone_api.hpp): the SLEIGH reader
// (decompile/engine/sleigh_reader.hh) on x86.sla and x86-64.sla, the PowerPC, ARM and AArch64 descriptions, printing, numbering and
// describing each instruction as Capstone 5.0.7 does (decompile/engine/capstone_x86.hh, capstone_risc.hh). A program's main() installs it
// once; core cannot reach the decompiler itself.
//
//     cb::decompile::install_capstone_provider();   // then cs_open(CS_ARCH_X86 / PPC / ARM / ARM64, ...) reads with CodeBreaker's disassembler
#pragma once

namespace cb::decompile {

void install_capstone_provider();

}  // namespace cb::decompile
