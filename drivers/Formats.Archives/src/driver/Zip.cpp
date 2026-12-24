// A zip file (formats/zip.hpp): its central directory's entries, directories (a name ending in '/') as folders without
// the slash. Zip64 archives are read too.
#include "Archive.hpp"

#include "formats/zip.hpp"
#include "core/fs.hpp"

#include <cstring>

namespace FormatsArchives {
namespace {

class Zip final : public Archive {
public:
    explicit Zip(const std::filesystem::path& path)
        : zip_(cb::formats::ZipArchive::from_bytes(cb::fs::read_file(path), cb::fs::to_text(path.filename()),
                                                   cb::formats::ZipArchive::Options{true, true})) {
        for (const auto& entry : zip_.entries()) {
            std::string name = entry.name;
            const bool directory = entry.is_directory();
            if (directory) {
                name.pop_back();
            }
            entries_.push_back({name, directory ? 0 : entry.size, "", directory});
        }
    }

    const char* Kind() const override { return "zip"; }

    std::vector<std::uint8_t> Read(std::size_t index) override {
        return zip_.read(zip_.entries()[index]);
    }

private:
    cb::formats::ZipArchive zip_;
};

}  // namespace

std::uint32_t ProbeZip(const std::filesystem::path& path, const std::uint8_t* head, std::size_t size) {
    // A local header at the start is how nearly every zip begins; a self-extracting one (an .exe with the archive at its
    // end) is told only by its central directory, and less surely: it is a program first.
    if (size >= 4 && std::memcmp(head, "PK\x03\x04", 4) == 0) {
        return 90;
    }
    try {
        return cb::formats::ZipArchive::read_central_directory(path, 64u << 20) ? 50 : 0;
    } catch (...) {
        return 0;
    }
}

std::unique_ptr<Archive> OpenZip(const std::filesystem::path& path) {
    return std::make_unique<Zip>(path);
}

}  // namespace FormatsArchives
