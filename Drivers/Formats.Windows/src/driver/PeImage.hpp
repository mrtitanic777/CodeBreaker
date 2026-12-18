// PeImage: one PE file read into what Core asks for: the machine, the image base, the sections and the functions
// (the entry point and the exports). The reading is CodeBreaker's PE reader (Formats.Windows: formats/pe.hpp); this
// keeps its answers in the shape the requests hand out. Read once, when the image opens.
#pragma once

#include "WindowsDriver.hpp"

#include <cstdint>
#include <stdexcept>
#include <string>
#include <vector>

namespace cb::formats::pe {
class Image;
}

namespace FormatsPe {

// Not a PE file, or one whose tables run past its end: CB_STATUS_INVALID_IMAGE_FORMAT.
struct PeFormatError : std::runtime_error {
    using std::runtime_error::runtime_error;
};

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

    // Whether `bytes` hold a PE32 or PE32+ file.
    static bool IsPe(const std::uint8_t* bytes, std::size_t size);

    std::uint16_t Machine() const { return machine_; }
    bool Is64Bit() const { return is64Bit_; }
    std::uint64_t ImageBase() const { return imageBase_; }
    std::uint64_t EntryPoint() const { return entryPoint_; }
    const std::string& ModuleName() const { return moduleName_; }
    const std::vector<PeSection>& Sections() const { return sections_; }
    const std::vector<PeFunction>& Functions() const { return functions_; }

    // Its imports, relocations and resources (the version-2 requests).
    const FormatsWindows::ImageTables& Tables() const { return tables_; }

    // Copies the file's bytes at a virtual address, stopping where its section's bytes in the file end.
    std::size_t Read(std::uint64_t address, void* buffer, std::size_t size) const;

private:
    void ReadTables(const cb::formats::pe::Image& image);

    const std::uint8_t* bytes_;
    std::size_t size_;
    std::uint16_t machine_ = 0;
    bool is64Bit_ = false;
    std::uint64_t imageBase_ = 0;
    std::uint64_t entryPoint_ = 0;
    std::string moduleName_;
    std::vector<PeSection> sections_;
    std::vector<PeFunction> functions_;
    FormatsWindows::ImageTables tables_;
};

}  // namespace FormatsPe
