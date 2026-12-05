#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <vector>

// The runtime's module loader. The runtime reads no XEX (docs/xbox360/runtime.md, 2.5): when CodeBreaker converts a game it
// writes each module's image into the program's own source (the module's module_image.cpp: the decoded image, the copy of the
// XEX header the guest reads, the imports and exports), so the program carries its game; this file places it in guest memory.
// A system module's data the runtime reads (xam.xex's, huduiskin.xex's) comes from the user's own system update instead, as a
// module image file (.x3m: CodeBreaker's formats/x360_module_image.hpp, written by `codebreaker x360-image`).
namespace xex
{
    struct Import
    {
        std::string library; // "xboxkrnl.exe" or "xam.xex"
        uint16_t ordinal = 0;
        uint32_t slot = 0;   // 4-byte import slot (.rdata) the loader fills
        uint32_t thunk = 0;  // 16-byte code thunk (.text) for function imports; 0 for variables
    };

    struct TlsInfo
    {
        uint32_t slotCount = 0;
        uint32_t rawDataAddress = 0;
        uint32_t dataSize = 0;
        uint32_t rawDataSize = 0;
    };

    struct Module
    {
        std::vector<uint8_t> header; // the XEX header, up to the PE data
        uint32_t imageBase = 0;
        uint32_t imageSize = 0;
        uint32_t entryPoint = 0;
        uint32_t defaultStackSize = 0;
        uint32_t titleId = 0;
        TlsInfo tls;
        std::vector<Import> imports;
        std::map<uint16_t, uint32_t> exports; // ordinal -> guest address
    };

    // A module's image compiled into the program (CodeBreaker writes it as the module's module_image.cpp).
    struct ImageImport
    {
        const char* library;
        uint16_t ordinal;
        uint32_t slot;
        uint32_t thunk;
    };

    struct ImageExport
    {
        uint16_t ordinal;
        uint32_t address;
    };

    struct Image
    {
        uint32_t imageBase;
        uint32_t imageSize;
        uint32_t entryPoint;
        uint32_t defaultStackSize;
        uint32_t titleId;
        TlsInfo tls;
        const uint8_t* header;   // the XEX header, up to the PE data
        uint32_t headerSize;
        const ImageImport* imports;
        uint32_t importCount;
        const ImageExport* exports;
        uint32_t exportCount;
        const uint8_t* bytes;    // imageSize bytes
    };

    // Copies a compiled-in image into guest memory at its base address (`name` is for the log).
    Module Load(const Image& image, const std::string& name);

    // Reads a module image file (.x3m) and copies its image into guest memory at its base address. Exits on a file it cannot read.
    Module Load(const std::string& path);

    // A module's image in host memory, for reading data out of a module the runtime does not load (the runtime replaces
    // xam.xex, but some XAM data, like its online schema, is handed to titles as is). From its module image (.x3m).
    struct HostImage
    {
        uint32_t base = 0;
        std::vector<uint8_t> bytes;
        // XEX resources (header 0x2FF: name[8], address, size), the sections of XexGetModuleSection.
        std::map<std::string, std::pair<uint32_t, uint32_t>> resources;
        const uint8_t* At(uint32_t address, uint32_t size) const
        {
            return address >= base && size <= bytes.size() && address - base <= bytes.size() - size
                ? bytes.data() + (address - base) : nullptr;
        }
    };
    HostImage ReadImage(const std::string& path);
}
