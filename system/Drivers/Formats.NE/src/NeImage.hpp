// NeImage: one NE file read into what Core asks for: its header's facts, its segments and its functions (the entry
// point and the exports). Read once, when the image opens; the requests only look the answers up.
#pragma once

#include "ByteReader.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace FormatsNe {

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

    // Where the "NE" header starts, or 0 when `bytes` hold no NE file.
    static std::uint64_t FindHeader(const ByteReader& file);

    const std::string& ModuleName() const { return moduleName_; }
    std::uint64_t EntryPoint() const { return entryPoint_; }
    const std::vector<NeSegment>& Segments() const { return segments_; }
    const std::vector<NeFunction>& Functions() const { return functions_; }

    // Copies the bytes at `address`, stopping where the segment's bytes in the file end; returns how many.
    std::size_t Read(std::uint64_t address, void* buffer, std::size_t size) const;

private:
    void ReadSegments(std::uint64_t header);
    void ReadEntryTable(std::uint64_t header);
    std::vector<std::pair<std::uint16_t, std::string>> ReadNames(std::uint64_t offset, std::uint64_t end) const;
    void NameExports(std::uint64_t header);

    ByteReader file_;
    std::string moduleName_;
    std::uint64_t entryPoint_ = 0;
    std::vector<NeSegment> segments_;
    std::vector<NeFunction> functions_;
};

}  // namespace FormatsNe
