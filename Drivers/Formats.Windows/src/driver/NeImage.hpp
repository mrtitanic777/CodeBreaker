// NeImage: one NE file read into what Core asks for: its header's facts, its segments and its functions (the entry
// point and the exports). The reading is CodeBreaker's NE reader (Formats.Windows: formats/ne.hpp); this keeps its
// answers in the shape the requests hand out. Read once, when the image opens.
#pragma once

#include <stdexcept>

#include "WindowsDriver.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace cb::formats::ne {
class Module;
}

namespace FormatsNe {

// Not an NE file, or one whose tables run past its end: CB_STATUS_INVALID_IMAGE_FORMAT.
struct ImageFormatError : std::runtime_error {
    using std::runtime_error::runtime_error;
};

constexpr std::uint16_t SegmentIsData = 0x0001;

struct NeSegment {
    std::uint16_t number = 0;       // from 1, as CS and the entry table count them
    std::uint64_t fileOffset = 0;   // 0: no bytes in the file (an uninitialized segment)
    std::uint32_t fileSize = 0;
    std::uint32_t memorySize = 0;
    std::uint16_t flags = 0;
};

struct NeFunction {
    std::uint64_t address = 0;  // segment << 16 | offset
    std::uint32_t ordinal = 0;  // 0 when not exported
    bool isEntryPoint = false;
    std::string name;
};

class NeImage {
public:
    // Reads the NE file in `bytes`; ImageFormatError when it is not one or a table runs past its end.
    NeImage(const std::uint8_t* bytes, std::size_t size);

    // Whether `bytes` hold an NE file (an MZ stub whose e_lfanew points at "NE").
    static bool IsNe(const std::uint8_t* bytes, std::size_t size);

    const std::string& ModuleName() const { return moduleName_; }
    std::uint64_t EntryPoint() const { return entryPoint_; }
    const std::vector<NeSegment>& Segments() const { return segments_; }
    const std::vector<NeFunction>& Functions() const { return functions_; }

    // Its imports, relocations and resources (the version-2 requests).
    const FormatsWindows::ImageTables& Tables() const { return tables_; }

    // Copies the bytes at `address`, stopping where the segment's bytes in the file end; returns how many.
    std::size_t Read(std::uint64_t address, void* buffer, std::size_t size) const;

private:
    void ReadTables(const cb::formats::ne::Module& module);

    const std::uint8_t* bytes_;
    std::size_t size_;
    std::string moduleName_;
    std::uint64_t entryPoint_ = 0;
    std::vector<NeSegment> segments_;
    std::vector<NeFunction> functions_;
    FormatsWindows::ImageTables tables_;
};

}  // namespace FormatsNe
