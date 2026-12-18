// The `processors` and `disasm` commands.
#include "ProcessorCommand.hpp"

#include "CodeBreaker.h"

#include <cstdint>
#include <cstdio>
#include <iomanip>
#include <string>
#include <utility>
#include <vector>

namespace Shell {
namespace {

struct Printer {
    std::ostream* out;
    unsigned addressBits;
};

int PrintInstruction(void* context, uint64_t address, const uint8_t* bytes, size_t length, const char* text) {
    const Printer& printer = *static_cast<Printer*>(context);
    char where[24];
    std::snprintf(where, sizeof where, printer.addressBits <= 16 ? "%04llX" : (printer.addressBits <= 32 ? "%08llX" : "%016llX"),
                  static_cast<unsigned long long>(address));
    std::string hex;
    for (size_t i = 0; i < length && i < 8; ++i) {
        char byte[4];
        std::snprintf(byte, sizeof byte, "%02X ", bytes[i]);
        hex += byte;
    }
    *printer.out << "  " << where << "  " << std::left << std::setw(25) << hex << text << '\n';
    return 0;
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
    for (uint32_t index = 0;; ++index) {
        CbProcessorInfo info{};
        info.size = sizeof info;
        if (CbSdk_EnumerateProcessors(index, &info) != CB_STATUS_SUCCESS) {
            return 0;
        }
        out << std::left << std::setw(10) << info.name << ' ' << info.summary << '\n';
        if (info.aliases[0] != '\0') {
            out << std::setw(10) << "" << "   also: " << info.aliases << '\n';
        }
    }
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
    std::size_t read = 0;
    status = CbCore_ReadImage(module, address, bytes.data(), bytes.size(), &read);
    CbCore_CloseHandle(module);
    if (processor.empty()) {
        errors << "CodeBreaker: " << file << ": no processor reads a " << image.machine << " image's code; name one with --processor\n";
        return 1;
    }
    if (CB_FAILED(status) || read == 0) {
        errors << "CodeBreaker: " << file << ": no bytes at that address\n";
        return 1;
    }
    bytes.resize(read);
    // A 16-bit image's address is a segment and an offset: the instructions are read at the offset.
    const uint64_t base = image.addressBits == 16 ? (address & 0xFFFF) : address;
    out << image.format << ' ' << image.machine << ", read as " << processor << '\n';
    Printer printer{&out, image.addressBits};
    status = CbSdk_Disassemble(processor.c_str(), bytes.data(), bytes.size(), base, count, PrintInstruction, &printer);
    if (CB_FAILED(status)) {
        errors << "CodeBreaker: " << processor << ": " << CbSdk_GetStatusName(status) << '\n';
        return 1;
    }
    return 0;
}

}  // namespace Shell
