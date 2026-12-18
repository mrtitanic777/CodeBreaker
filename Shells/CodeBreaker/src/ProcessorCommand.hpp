// The processor commands: `processors`, every processor CodeBreaker reads; `disasm <file>`, a program's instructions,
// its bytes read through its format driver (Core) and its instructions through the one disassembler (the SDK).
#pragma once

#include <ostream>
#include <string>
#include <vector>

namespace Shell {

int ListProcessors(std::ostream& out);
// disasm <file> [--processor <name>] [--address <hex>] [--count <n>]. Returns the exit code.
int Disassemble(const std::vector<std::string>& arguments, std::ostream& out, std::ostream& errors);

// The processor that reads an image's machine ("x86" and 16 address bits: "x86-16"), or "" when there is none.
std::string ProcessorOf(const std::string& machine, unsigned addressBits);

}  // namespace Shell
