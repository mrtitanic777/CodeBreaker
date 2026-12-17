// PeImage: one PE file read into what Core asks for: the machine, the image base, the sections and the functions
// (the entry point and the exports). Read once, when the image opens; the requests only look the answers up.
#pragma once

#include "PeFile.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace FormatsPe {

struct PeSection {
    std::string name;
    std::uint32_t virtualAddress = 0;  // an RVA
    std::uint32_t virtualSize = 0;
    std::uint32_t fileOffset = 0;
    std::uint32_t fileSize = 0;
    std::uint32_t characteristics = 0;
};

struct PeFunction {
    std::uint64_t address = 0;  // a virtual address
    std::uint32_t ordinal = 0;  // 0 when not exported
    bool isEntryPoint = false;
    std::string name;
};

class PeImage {
public:
    // Reads the PE file in `bytes`; PeFormatError when it is not one or a table runs past its end.
    PeImage(const std::uint8_t* bytes, std::size_t size);

    // Where the "PE\0\0" signature is, or 0 when `bytes` hold no PE32 or PE32+ file.
    static std::uint64_t FindHeader(const PeFile& file);

    std::uint16_t Machine() const { return machine_; }
    bool Is64Bit() const { return is64Bit_; }
    std::uint64_t ImageBase() const { return imageBase_; }
    std::uint64_t EntryPoint() const { return entryPoint_; }
    const std::string& ModuleName() const { return moduleName_; }
    const std::vector<PeSection>& Sections() const { return sections_; }
    const std::vector<PeFunction>& Functions() const { return functions_; }

    // Copies the file's bytes at a virtual address, stopping where its section's bytes in the file end.
    std::size_t Read(std::uint64_t address, void* buffer, std::size_t size) const;

private:
    void ReadSections(std::uint64_t table, std::uint16_t count);
    void ReadExports(std::uint32_t directory, std::uint32_t directorySize);
    // The file offset of an RVA inside a section's bytes in the file; 0 when the file has no byte there.
    std::uint64_t FileOffsetOf(std::uint64_t rva) const;

    PeFile file_;
    std::uint16_t machine_ = 0;
    bool is64Bit_ = false;
    std::uint64_t imageBase_ = 0;
    std::uint64_t entryPoint_ = 0;
    std::string moduleName_;
    std::vector<PeSection> sections_;
    std::vector<PeFunction> functions_;
};

}  // namespace FormatsPe
