// ConsoleImage: what Formats.Consoles.dll answers Core with for any console's program, whatever its reader: the
// machine, where the program sits in the CPU's address space (each piece a section, with the file bytes it holds),
// its entry points. Each console is an adapter (one file each: Nes.cpp, GameBoy.cpp ...) from its reader -- the
// migrated C++ reader the rest of CodeBreaker calls (formats/<console>.hpp) -- to a ConsoleImage, registered at
// load with a ConsoleFormat. ConsoleDispatch.cpp answers Core's requests for every console alike.
#pragma once

#include "CbDriver.h"

#include <cstdint>
#include <exception>
#include <string>
#include <vector>

namespace FormatsConsoles {

struct ConsoleSection {
    std::string name;
    std::uint64_t address = 0;     // where the CPU sees its first byte
    std::uint64_t size = 0;        // bytes in the CPU's address space
    std::uint64_t fileOffset = 0;  // where its bytes are in the file
    std::uint64_t fileSize = 0;    // how many of them the file holds (0: none, RAM or a mirror)
    std::uint32_t flags = CB_SECTION_CODE | CB_SECTION_READABLE | CB_SECTION_EXECUTABLE;
};

struct ConsoleFunction {
    std::uint64_t address = 0;
    std::string name;              // the vector's name ("reset", "nmi"), or ""
    bool isEntryPoint = false;
};

struct ConsoleImage {
    std::string format;            // "NES", "GB" (CbImageInfo.format: 15 characters at most)
    std::string machine;           // "6502", "SM83" ...
    std::string name;              // the title the header gives, or ""
    std::uint32_t addressBits = 16;
    std::uint64_t entryPoint = 0;
    std::vector<ConsoleSection> sections;
    std::vector<ConsoleFunction> functions;   // the entry point first
};

// Not this console's program, or one its reader refuses: CB_STATUS_INVALID_IMAGE_FORMAT.
struct ConsoleFormatError : std::exception {};

// A console: how sure it is the bytes are its own (0 to 100: only a header's magic earns 100), and its adapter.
struct ConsoleFormat {
    const char* name;
    std::uint32_t (*probe)(const std::uint8_t* bytes, std::size_t size);
    ConsoleImage (*load)(const std::uint8_t* bytes, std::size_t size);   // throws on what its reader refuses
};

// The consoles registered (each adapter file registers its own, when the DLL loads).
const std::vector<const ConsoleFormat*>& Consoles();
struct Registration {
    explicit Registration(const ConsoleFormat& format);
};

}  // namespace FormatsConsoles
