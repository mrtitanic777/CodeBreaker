// A Microsoft cabinet (formats/cab.hpp): its files, by their stored names with '\' turned to '/'. A file's bytes are
// a slice of its folder's decompressed stream; the last folder decompressed is kept, since a cabinet's files are
// usually read in order and a folder holds many.
#include "Archive.hpp"

#include "formats/cab.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <optional>
#include <stdexcept>

namespace FormatsArchives {
namespace {

class Cabinet final : public Archive {
public:
    explicit Cabinet(const std::filesystem::path& path) : cabinet_(cb::formats::cab::read(path)) {
        for (const auto& file : cabinet_.files) {
            std::string name = file.name;
            std::replace(name.begin(), name.end(), '\\', '/');
            entries_.push_back({name, file.size, DosTime(file.date, file.time), false});
        }
    }

    const char* Kind() const override { return "cab"; }

    std::vector<std::uint8_t> Read(std::size_t index) override {
        const auto& file = cabinet_.files[index];
        const std::size_t folder = cabinet_.folder_of(file);
        if (folder_ != folder) {
            stream_ = cb::formats::cab::folder_stream(cabinet_, folder);
            folder_ = folder;
        }
        if (std::uint64_t{file.offset} + file.size > stream_.size()) {
            throw std::runtime_error("the file runs past its folder's data");
        }
        return std::vector<std::uint8_t>(stream_.begin() + file.offset, stream_.begin() + file.offset + file.size);
    }

private:
    cb::formats::cab::Cabinet cabinet_;
    std::optional<std::size_t> folder_;
    cb::Bytes stream_;
};

}  // namespace

std::uint32_t ProbeCabinet(const std::uint8_t* head, std::size_t size) {
    // "MSCF", then the reserved word that is zero in every cabinet
    return size >= 36 && std::memcmp(head, "MSCF", 4) == 0 && head[4] == 0 && head[5] == 0 && head[6] == 0 && head[7] == 0
               ? 100
               : 0;
}

std::unique_ptr<Archive> OpenCabinet(const std::filesystem::path& path) {
    return std::make_unique<Cabinet>(path);
}

std::string DosTime(std::uint16_t date, std::uint16_t time) {
    if (date == 0) {
        return {};
    }
    char text[20];
    std::snprintf(text, sizeof text, "%04u-%02u-%02u %02u:%02u", 1980u + (date >> 9), (date >> 5) & 15u, date & 31u,
                  static_cast<unsigned>(time >> 11), (time >> 5) & 63u);
    return text;
}

}  // namespace FormatsArchives
