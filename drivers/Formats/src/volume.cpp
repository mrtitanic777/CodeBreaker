#include "formats/volume.hpp"

#include <algorithm>
#include <format>
#include <utility>

#include "core/error.hpp"
#include "core/fs.hpp"
#include "core/text.hpp"

namespace cb::formats::media {

namespace {
constexpr const char* kReader = "media";
}  // namespace

// ---- Source ---------------------------------------------------------------------------------------------------------------

Source::Source(const std::filesystem::path& file, std::uint64_t offset)
    : file_(std::make_shared<fs::RandomFile>(file, fs::FileMode::Read)), offset_(offset), file_size_(file_->size()) {}

Source Source::shifted(std::uint64_t more) const {
    Source s = *this;
    s.offset_ += more;
    return s;
}

Bytes Source::read(std::uint64_t at, std::uint64_t count) const {
    if (count == 0 || at > file_size_ || offset_ > file_size_ - at) return {};
    const std::uint64_t pos = offset_ + at;
    return file_->read_at(pos, static_cast<std::size_t>(std::min(count, file_size_ - pos)));
}

std::string_view kind_name(VolumeKind kind) {
    switch (kind) {
    case VolumeKind::Fat12: return "fat12";
    case VolumeKind::Fat16: return "fat16";
    case VolumeKind::Fat32: return "fat32";
    case VolumeKind::Iso9660: return "iso9660";
    case VolumeKind::Bundle: return "bundle";
    case VolumeKind::Stfs: return "stfs";
    case VolumeKind::Xdvdfs: return "xdvdfs";
    case VolumeKind::God: return "god";
    case VolumeKind::Fatx: return "fatx";
    case VolumeKind::Nand: return "nand";
    case VolumeKind::HeavyIron: return "heavyiron";
    case VolumeKind::Zar: return "zar";
    case VolumeKind::Xzp: return "xzp";
    case VolumeKind::Pck: return "pck";
    case VolumeKind::Parts: return "parts";
    case VolumeKind::DellBios: return "dell-bios";
    case VolumeKind::HfsPlus: return "hfsplus";
    case VolumeKind::Uefi: return "uefi";
    }
    return "?";
}

std::filesystem::path safe_relative_path(std::string_view path) {
    std::filesystem::path out;
    const std::string slashed = text::replace_all(path, "\\", "/");
    for (std::string_view part : text::split(slashed, '/')) {
        if (part.empty() || part == "." || part == "..") continue;
        std::string clean(part);
        for (char& c : clean)
            if (std::string_view("<>:\"|?*").find(c) != std::string_view::npos || static_cast<unsigned char>(c) < 32) c = '_';
        out /= std::filesystem::u8path(clean);
    }
    if (out.empty()) throw FormatError(kReader, 0, std::format("'{}' has no usable file name", path));
    return out;
}

}  // namespace cb::formats::media
