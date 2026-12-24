// Archive: what Formats.Archives.dll answers Core with for any archive, whatever its reader: its kind, its entries
// (path with '/', size, time, folder or file) and their bytes. Each format is an adapter over its reader (Cabinet.cpp,
// Zip.cpp); ArchivesDriver.cpp answers Core's volume requests for all alike.
#pragma once

#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace FormatsArchives {

struct ArchiveEntry {
    std::string path;
    std::uint64_t size = 0;
    std::string when;   // "YYYY-MM-DD HH:MM", or ""
    bool isDirectory = false;
};

class Archive {
public:
    virtual ~Archive() = default;
    virtual const char* Kind() const = 0;
    const std::vector<ArchiveEntry>& Entries() const { return entries_; }
    // The whole of entry `index` (a file's; throws what the reader throws for a damaged one).
    virtual std::vector<std::uint8_t> Read(std::size_t index) = 0;

protected:
    std::vector<ArchiveEntry> entries_;
};

// How sure each format is of a file (0 to 100), and its adapter's opening (throws on what its reader refuses).
std::uint32_t ProbeCabinet(const std::uint8_t* head, std::size_t size);
std::unique_ptr<Archive> OpenCabinet(const std::filesystem::path& path);
std::uint32_t ProbeZip(const std::filesystem::path& path, const std::uint8_t* head, std::size_t size);
std::unique_ptr<Archive> OpenZip(const std::filesystem::path& path);

// An MS-DOS date and time as "YYYY-MM-DD HH:MM" ("" for none).
std::string DosTime(std::uint16_t date, std::uint16_t time);

}  // namespace FormatsArchives
