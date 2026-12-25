// part.cpp -- what Toolchain brings to CodeBreaker: its commands (base/part.hpp).
// cb-unity: alone (a program without parts must not link in what this one needs)
#include "base/part.hpp"
#include "toolchain/x86asm/command.hpp"

namespace cb::parts {

namespace {

constexpr CommandDoc kDocs[] = {
    {"nasm", "nasm <NASM's arguments>", "x86asm, CodeBreaker's own x86 assembler, run on files as NASM is (NASM 3.02 with the MASM mode: --masm)"},
};

void introduce(Commands& commands, const Surroundings& /*around*/) {
    // x86asm, CodeBreaker's own assembler, as nasm.exe was (NASM 3.02 with the MASM mode): `codebreaker nasm -f bin x.asm`
    commands.set("nasm", [](std::span<const std::string> args) -> int { return build::x86asm::run_nasm_command(args); });
}

}  // namespace

extern const Part Toolchain;
const Part Toolchain{"Toolchain", kDocs, introduce};

}  // namespace cb::parts
