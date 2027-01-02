// formats/volume.hpp -- what a volume of files is, whatever holds it: an image file read from an offset on (Source), one file or folder
// (Entry), and the interface every kind of volume gives (Volume). The disc and disk images are formats/media.hpp, the Xbox containers
// formats/xbox/volumes.hpp.
#pragma once

#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "core/bytes.hpp"
#include "core/random_file.hpp"

namespace cb::formats::media {

// Bytes of an image file from an offset on, read as asked for. Copies share the open file.
class Source {
public:
    // Opens the image for reading; NotFoundError / AccessError when it cannot be.
    explicit Source(const std::filesystem::path& file, std::uint64_t offset = 0);
    // The same file, `more` bytes further in.
    Source shifted(std::uint64_t more) const;

    const std::filesystem::path& path() const { return file_->path(); }
    std::uint64_t offset() const { return offset_; }
    // The size of the whole image file.
    std::uint64_t file_size() const { return file_size_; }
    // Up to `count` bytes at `at` (relative to the offset): fewer if the file ends first, none beyond it.
    Bytes read(std::uint64_t at, std::uint64_t count) const;

private:
    std::shared_ptr<fs::RandomFile> file_;
    std::uint64_t offset_ = 0;
    std::uint64_t file_size_ = 0;
};

enum class VolumeKind {
    Fat12, Fat16, Fat32, Iso9660, Bundle,
    // the Xbox containers (formats/xbox/volumes.hpp)
    Stfs, Xdvdfs, God, Fatx, Nand, HeavyIron, Zar, Xzp, Pck, Parts,
    DellBios,   // (formats/dell_bios.hpp)
    HfsPlus,    // (formats/hfsplus.hpp)
    Uefi,       // (formats/uefi.hpp)
};
// "fat12" | "fat16" | "fat32" | "iso9660" | "bundle" | "stfs" | "xdvdfs" | "god" | "fatx" | "nand" | "heavyiron" | "zar" | "xzp" | "pck" | "parts" | "dell-bios" | "hfsplus" | "uefi"
std::string_view kind_name(VolumeKind kind);

// One extent of a file on an ISO 9660 disc: where it starts (a block) and how long it is.
struct Extent {
    std::uint64_t block = 0, size = 0;
};

// One file or folder of a volume.
struct Entry {
    std::string path;                 // folders separated by '/'
    std::uint64_t size = 0;
    bool is_dir = false;
    // FAT: the first cluster. ISO 9660: the first block. Bundle: where the module's header is.
    std::uint64_t start = 0;
    std::string when;                 // "YYYY-MM-DD HH:MM", empty when the volume does not say
    std::string short_name;           // the 8.3 / primary name's path (what --plain shows); the path when there is none
    std::uint8_t attributes = 0;      // FAT attributes
    std::vector<Extent> extents;      // ISO 9660: the runs the data is stored in
};

// One line of a volume's boot-sector or volume-descriptor facts, in the order they are shown. `text` is what is shown;
// `number` is present for the fields that are counts.
struct BootField {
    std::string name;
    std::string text;
    std::optional<std::int64_t> number;
};

// What every kind of volume gives.
class Volume {
public:
    virtual ~Volume() = default;
    virtual VolumeKind kind() const = 0;
    // The volume's name. A FAT volume with no name in its boot sector takes the one of the label entry in its root folder
    // when `files()` has read it.
    const std::string& label() const { return label_; }
    // Where in the image file the volume is, in words ("partition at sector 63, type 06"); empty for the whole file.
    const std::string& where() const { return where_; }
    std::span<const BootField> boot() const { return boot_; }
    // Every file and folder, folders before what is in them. Read once, then kept.
    virtual const std::vector<Entry>& files() = 0;
    // The contents of a file (empty for a folder).
    virtual Bytes read(const Entry& entry) = 0;

protected:
    std::string label_, where_;
    std::vector<BootField> boot_;
};

// A path inside an image as a relative path that is safe to create: '/' and '\' separate folders, empty, "." and ".."
// parts are dropped, characters Windows refuses (< > : " | ? * and controls) become '_'. FormatError when nothing is left.
std::filesystem::path safe_relative_path(std::string_view path);

}  // namespace cb::formats::media
