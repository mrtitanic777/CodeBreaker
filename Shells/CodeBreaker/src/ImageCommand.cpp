// The `open` command: what Core's driver says of a file. A 16-bit image's addresses print as segment:offset.
#include "ImageCommand.hpp"

#include "CodeBreaker.h"

#include <cstdio>
#include <string>

namespace Shell {
namespace {

std::string Hexadecimal(uint64_t value, int digits) {
    char text[32];
    std::snprintf(text, sizeof text, "%0*llX", digits, static_cast<unsigned long long>(value));
    return text;
}

std::string FormatAddress(uint64_t address, uint32_t addressBits) {
    if (addressBits == 16) {
        return Hexadecimal(address >> 16, 4) + ":" + Hexadecimal(address & 0xFFFF, 4);
    }
    return "0x" + Hexadecimal(address, addressBits == 64 ? 16 : 8);
}

std::string SectionKind(uint32_t flags) {
    std::string kind = (flags & CB_SECTION_CODE) != 0 ? "code" : ((flags & CB_SECTION_DATA) != 0 ? "data" : "-");
    return kind + ((flags & CB_SECTION_WRITABLE) != 0 ? ", writable" : "");
}

void PrintSections(CbHandle module, const CbImageInfo& image, std::ostream& out) {
    out << "\nSections (" << image.sectionCount << ")\n";
    for (uint32_t index = 0;; ++index) {
        CbSectionInfo section{};
        section.size = sizeof section;
        if (CbCore_EnumerateSections(module, index, &section) != CB_STATUS_SUCCESS) {
            return;
        }
        out << "  " << FormatAddress(section.address, image.addressBits) << "  memory " << section.memorySize
            << ", file " << section.fileSize << " at 0x" << Hexadecimal(section.fileOffset, 1) << "  "
            << SectionKind(section.flags) << "  " << section.name << '\n';
    }
}

void PrintFunctions(CbHandle module, const CbImageInfo& image, std::ostream& out) {
    out << "\nFunctions (" << image.functionCount << ")\n";
    for (uint32_t index = 0;; ++index) {
        CbFunctionInfo function{};
        function.size = sizeof function;
        if (CbCore_EnumerateFunctions(module, index, &function) != CB_STATUS_SUCCESS) {
            return;
        }
        out << "  " << FormatAddress(function.address, image.addressBits);
        if ((function.flags & CB_FUNCTION_ENTRY_POINT) != 0) {
            out << "  entry";
        }
        if ((function.flags & CB_FUNCTION_EXPORTED) != 0) {
            out << "  export @" << function.ordinal;
        }
        out << "  " << function.name << '\n';
    }
}

}  // namespace

int ShowImage(const std::vector<std::string>& arguments, std::ostream& out, std::ostream& errors) {
    if (arguments.size() < 2 || arguments.size() > 3 || (arguments.size() == 3 && arguments[2] != "--no-functions")) {
        errors << "usage: CodeBreaker open <file> [--no-functions]\n";
        return 2;
    }
    CbHandle module = CB_INVALID_HANDLE;
    CbStatus status = CbCore_OpenImage(arguments[1].c_str(), 0, &module);
    CbImageInfo image{};
    image.size = sizeof image;
    if (CB_SUCCEEDED(status)) {
        status = CbCore_QueryImage(module, &image);
    }
    if (CB_FAILED(status)) {
        errors << "CodeBreaker: " << arguments[1] << ": " << CbSdk_GetStatusName(status) << '\n';
        if (module != CB_INVALID_HANDLE) {
            CbCore_CloseHandle(module);
        }
        return 1;
    }
    out << image.format << ' ' << image.machine << ", " << image.addressBits << "-bit";
    if (image.moduleName[0] != '\0') {
        out << ", module " << image.moduleName;
    }
    out << "\nEntry point " << (image.entryPoint != 0 ? FormatAddress(image.entryPoint, image.addressBits) : "none")
        << '\n';
    PrintSections(module, image, out);
    if (arguments.size() == 2) {
        PrintFunctions(module, image, out);
    }
    CbCore_CloseHandle(module);
    return 0;
}

}  // namespace Shell
