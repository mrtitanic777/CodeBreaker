// The `processors` and `disasm` commands: the processors and their instructions through the library SDK (cb/disasm.h:
// the one disassembler), a program's bytes through Core.
#include "ProcessorCommand.hpp"

#include "CodeBreaker.h"
#include "cb/cb.h"
#include "cb/disasm.h"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <iomanip>
#include <string>
#include <utility>
#include <vector>

namespace Shell {
namespace {

void PrintInstruction(std::ostream& out, unsigned addressBits, const cb_instruction& instruction, const uint8_t* bytes) {
    char where[24];
    std::snprintf(where, sizeof where, addressBits <= 16 ? "%04llX" : (addressBits <= 32 ? "%08llX" : "%016llX"),
                  static_cast<unsigned long long>(instruction.address));
    std::string hex;
    for (uint32_t i = 0; i < instruction.length && i < 8; ++i) {
        char byte[4];
        std::snprintf(byte, sizeof byte, "%02X ", bytes[i]);
        hex += byte;
    }
    std::string text = instruction.flow == CB_FLOW_INVALID ? std::string("(not an instruction)") : instruction.mnemonic;
    if (instruction.operands[0] != '\0') {
        text += std::string(" ") + instruction.operands;
    }
    out << "  " << where << "  " << std::left << std::setw(25) << hex << text << '\n';
}

// The library SDK, started once for this process (its data root: the checkout or the installed share folder).
bool StartLibrary(std::ostream& errors) {
    static const cb_status started = cb_init(nullptr);
    if (started != CB_OK) {
        errors << "CodeBreaker: " << cb_last_error() << '\n';
    }
    return started == CB_OK;
}

}  // namespace

std::string ProcessorOf(const std::string& machine, unsigned addressBits) {
    static const std::pair<const char*, const char*> table[] = {
        {"x64", "x86-64"},       {"x86-64", "x86-64"},  {"PowerPC", "ppc"},     {"6502", "6502"},     {"65C02", "65c02"},
        {"Z80", "z80"},          {"SM83", "sm83"},      {"68000", "m68k"},      {"65816", "65816"},   {"ARM7TDMI", "arm"},
        {"ARM9", "arm9"},        {"ARM11", "arm11"},    {"ARMv7", "armv7"},     {"ARM64", "a64"},     {"MIPS R4300", "r4300"},
        {"R3000A", "mips"},      {"R5900", "r5900"},    {"SH-2", "sh2"},        {"SH-4", "sh4"},      {"HuC6280", "huc6280"},
        {"TLCS-900H", "tlcs900"}, {"V810", "v810"},     {"CP1610", "cp1610"},   {"F8", "f8"},         {"8048", "i8048"},
        {"6809", "m6809"},       {"MIPS", "mips"},
    };
    if (machine == "x86") {
        return addressBits == 16 ? "x86-16" : "x86-32";
    }
    for (const auto& [name, processor] : table) {
        if (machine == name) {
            return processor;
        }
    }
    return {};
}

int ListProcessors(std::ostream& out) {
    size_t count = 0;
    const cb_arch* processors = cb_arch_list(&count);
    for (size_t i = 0; i < count; ++i) {
        out << std::left << std::setw(10) << processors[i].name << ' ' << processors[i].summary << '\n';
        if (processors[i].aliases[0] != '\0') {
            out << std::setw(10) << "" << "   also: " << processors[i].aliases << '\n';
        }
    }
    return 0;
}

int Disassemble(const std::vector<std::string>& arguments, std::ostream& out, std::ostream& errors) {
    std::string file, processor;
    bool haveAddress = false;
    uint64_t address = 0;
    uint32_t count = 20;
    for (std::size_t i = 1; i < arguments.size(); ++i) {
        const std::string& argument = arguments[i];
        if (argument == "--processor" && i + 1 < arguments.size()) {
            processor = arguments[++i];
        } else if (argument == "--address" && i + 1 < arguments.size()) {
            address = std::stoull(arguments[++i], nullptr, 16);
            haveAddress = true;
        } else if (argument == "--count" && i + 1 < arguments.size()) {
            count = static_cast<uint32_t>(std::stoul(arguments[++i]));
        } else if (file.empty() && argument.rfind("--", 0) != 0) {
            file = argument;
        } else {
            file.clear();
            break;
        }
    }
    if (file.empty() || count == 0) {
        errors << "usage: CodeBreaker disasm <file> [--processor <name>] [--address <hex>] [--count <n>]\n";
        return 2;
    }
    CbHandle module = CB_INVALID_HANDLE;
    CbStatus status = CbCore_OpenImage(file.c_str(), 0, &module);
    CbImageInfo image{};
    image.size = sizeof image;
    if (CB_SUCCEEDED(status)) {
        status = CbCore_QueryImage(module, &image);
    }
    if (CB_FAILED(status)) {
        errors << "CodeBreaker: " << file << ": " << CbSdk_GetStatusName(status) << '\n';
        if (module != CB_INVALID_HANDLE) {
            CbCore_CloseHandle(module);
        }
        return 1;
    }
    if (processor.empty()) {
        processor = ProcessorOf(image.machine, image.addressBits);
    }
    if (!haveAddress) {
        address = image.entryPoint;
    }
    std::vector<uint8_t> bytes(static_cast<std::size_t>(count) * 16);
    std::size_t bytesRead = 0;
    status = CbCore_ReadImage(module, address, bytes.data(), bytes.size(), &bytesRead);
    CbCore_CloseHandle(module);
    if (processor.empty()) {
        errors << "CodeBreaker: " << file << ": no processor reads a " << image.machine << " image's code; name one with --processor\n";
        return 1;
    }
    if (CB_FAILED(status) || bytesRead == 0) {
        errors << "CodeBreaker: " << file << ": no bytes at that address\n";
        return 1;
    }
    bytes.resize(bytesRead);
    // A 16-bit image's address is a segment and an offset: the instructions are read at the offset.
    const uint64_t base = image.addressBits == 16 ? (address & 0xFFFF) : address;
    if (!StartLibrary(errors)) {
        return 1;
    }
    out << image.format << ' ' << image.machine << ", read as " << processor << '\n';
    cb_instructions* instructions = nullptr;
    if (cb_disasm(processor.c_str(), bytes.data(), bytes.size(), base, count, &instructions) != CB_OK) {
        errors << "CodeBreaker: " << cb_last_error() << '\n';
        return 1;
    }
    size_t read = 0;
    const cb_instruction* list = cb_instructions_data(instructions, &read);
    for (size_t i = 0; i < read; ++i) {
        // (a word-addressed processor counts its addresses in words: the CP1610's)
        const std::size_t offset = static_cast<std::size_t>(list[i].address - base) * (processor == "cp1610" ? 2 : 1);
        PrintInstruction(out, image.addressBits, list[i], bytes.data() + std::min(offset, bytes.size()));
    }
    cb_instructions_free(instructions);
    return 0;
}

}  // namespace Shell
