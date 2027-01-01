// formats/hfsplus.hpp -- an HFS Plus volume (Mac OS Extended: "H+", or "HX" with case kept) read as a volume of files.
//
//     if (auto at = hfsplus::find(source))                     where in an image a volume begins: at its start, or after boot code
//         auto v = hfsplus::HfsPlusVolume::open(source.shifted(*at));
//
// The catalog's leaves are walked in order; a file in more than eight pieces has the rest in the extents overflow tree. A resource fork that is
// not empty is a file of its own, "<name>.rsrc". Compressed files and the journal are not read; nothing is written.
//
// Picasso PC keeps its system volume this way: 9 KB of boot code, then the volume, and no partition table.
#pragma once

#include <array>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "core/bytes.hpp"
#include "formats/volume.hpp"

namespace cb::formats::hfsplus {

// A run of allocation blocks.
struct Run {
    std::uint32_t first = 0, count = 0;
};

// One fork of a file: its length, and the blocks it is in.
struct Fork {
    std::uint64_t size = 0;
    std::vector<Run> runs;
};

// The offset (from the source's own) of the first HFS Plus volume in the first 64 KB of an image, on a 512-byte boundary.
std::optional<std::uint64_t> find(const media::Source& source);
// The same, in an image of `size` bytes whose first bytes are `front`.
std::optional<std::uint64_t> find(ByteView front, std::uint64_t size);

class HfsPlusVolume final : public media::Volume {
public:
    // FormatError when there is no volume at the start of `source`, or its catalog cannot be read.
    static HfsPlusVolume open(media::Source source, std::string where = {});

    media::VolumeKind kind() const override { return media::VolumeKind::HfsPlus; }
    const std::vector<media::Entry>& files() override { return entries_; }
    Bytes read(const media::Entry& entry) override;

private:
    explicit HfsPlusVolume(media::Source source) : source_(std::move(source)) {}
    Bytes read_fork(const Fork& fork) const;
    void read_overflow(const Fork& tree);
    void read_catalog(const Fork& tree);
    void complete(Fork& fork, std::uint32_t file, std::uint8_t which, std::uint32_t blocks) const;

    media::Source source_;
    std::uint32_t block_ = 0, blocks_ = 0;
    std::map<std::array<std::uint32_t, 3>, std::vector<Run>> overflow_;   // {file, fork, first block of the file} -> the runs from there
    std::vector<Fork> forks_;                                            // Entry::start is an index here
    std::vector<media::Entry> entries_;
};

}  // namespace cb::formats::hfsplus
