// Tests of formats/hfsplus.hpp on a small volume made here: a folder, a file in nine pieces (the ninth in the extents overflow tree), a resource fork,
// and boot code before the volume.
#include "formats/hfsplus.hpp"

#include <string>
#include <string_view>
#include <vector>

#include "core/error.hpp"
#include "core/fs.hpp"
#include "core/testing.hpp"
#include "formats/detect.hpp"

using namespace cb;
namespace hfsplus = cb::formats::hfsplus;
namespace media = cb::formats::media;

namespace {

constexpr std::size_t kBlock = 512, kBlocks = 128, kExtentsAt = 4, kCatalogAt = 8;   // (each tree: a header node and one leaf, 512 bytes each)

void put(Bytes& b, std::size_t at, std::uint64_t v, int width) {
    for (int k = 0; k < width; ++k) b[at + static_cast<std::size_t>(k)] = static_cast<std::uint8_t>(v >> (8 * (width - 1 - k)));
}
void add(Bytes& b, std::uint64_t v, int width) {
    b.resize(b.size() + static_cast<std::size_t>(width));
    put(b, b.size() - static_cast<std::size_t>(width), v, width);
}

struct Piece {
    std::uint32_t first, count;
};
void add_pieces(Bytes& b, const std::vector<Piece>& pieces) {
    for (std::size_t k = 0; k < 8; ++k) add(b, k < pieces.size() ? pieces[k].first : 0, 4), add(b, k < pieces.size() ? pieces[k].count : 0, 4);
}
void add_fork(Bytes& b, std::uint64_t size, std::uint32_t blocks, const std::vector<Piece>& pieces) {
    add(b, size, 8), add(b, 0, 4), add(b, blocks, 4);
    add_pieces(b, pieces);
}

Bytes catalog_key(std::uint32_t parent, std::string_view name) {
    Bytes b;
    add(b, 6 + 2 * name.size(), 2), add(b, parent, 4), add(b, name.size(), 2);
    for (const char c : name) add(b, static_cast<std::uint8_t>(c), 2);
    return b;
}
Bytes folder(std::uint32_t parent, std::string_view name, std::uint32_t id) {
    Bytes b = catalog_key(parent, name);
    const std::size_t at = b.size();
    add(b, 1, 2);
    b.resize(at + 88);
    put(b, at + 8, id, 4);
    return b;
}
Bytes file(std::uint32_t parent, std::string_view name, std::uint32_t id, std::uint64_t size, std::uint32_t blocks, const std::vector<Piece>& pieces,
           std::uint64_t resource_size = 0, const std::vector<Piece>& resource = {}) {
    Bytes b = catalog_key(parent, name);
    const std::size_t at = b.size();
    add(b, 2, 2);
    b.resize(at + 88);
    put(b, at + 8, id, 4);
    put(b, at + 16, 3786912000u, 4);   // 2024-01-01 00:00
    add_fork(b, size, blocks, pieces);
    add_fork(b, resource_size, resource.empty() ? 0 : 1, resource);
    return b;
}

// A tree of two nodes, `node` bytes each, at `at` of the volume.
void tree(Bytes& volume, std::size_t at, std::size_t node, const std::vector<Bytes>& records) {
    volume[at + 8] = 1;
    put(volume, at + 24, 1, 4), put(volume, at + 28, 1, 4), put(volume, at + 32, node, 2);
    const std::size_t leaf = at + node;
    volume[leaf + 8] = 0xFF;
    put(volume, leaf + 10, records.size(), 2);
    std::size_t to = 14;
    for (std::size_t k = 0; k < records.size(); ++k) {
        put(volume, leaf + node - 2 * (k + 1), to, 2);
        std::copy(records[k].begin(), records[k].end(), volume.begin() + static_cast<std::ptrdiff_t>(leaf + to));
        to += records[k].size();
    }
    put(volume, leaf + node - 2 * (records.size() + 1), to, 2);
}

Bytes volume() {
    Bytes v(kBlock * kBlocks, 0);
    for (std::size_t k = 40; k < kBlocks; ++k) std::fill_n(v.begin() + static_cast<std::ptrdiff_t>(k * kBlock), kBlock, static_cast<std::uint8_t>(k));
    put(v, 1024, 0x482B, 2), put(v, 1026, 4, 2), put(v, 1024 + 32, 2, 4), put(v, 1024 + 36, 1, 4), put(v, 1024 + 40, kBlock, 4), put(v, 1024 + 44, kBlocks, 4);
    Bytes forks;
    add_fork(forks, 2 * kBlock, 2, {{kExtentsAt, 2}});
    add_fork(forks, 4 * 1024, 8, {{kCatalogAt, 8}});
    std::copy(forks.begin(), forks.end(), v.begin() + 1024 + 192);
    Bytes more;   // the ninth piece of file 17's data fork
    add(more, 10, 2), add(more, 0, 2), add(more, 17, 4), add(more, 8, 4);
    add_pieces(more, {{90, 1}});
    tree(v, kExtentsAt * kBlock, kBlock, {more});
    std::vector<Piece> eight;
    for (std::uint32_t k = 0; k < 8; ++k) eight.push_back({40 + 2 * k, 1});
    tree(v, kCatalogAt * kBlock, 2048, {folder(1, "Disk", 2), folder(2, "Apps", 16), file(2, "a/b", 18, 3, 1, {{60, 1}}, 5, {{70, 1}}), file(16, "pieces", 17, 8 * kBlock + 10, 9, eight)});
    return v;
}

}  // namespace

CB_TEST("formats.hfsplus.files_folders_pieces_and_resource_forks", [] {
    const fs::ScopedTempDir dir("hfsplus-test");
    for (const std::size_t boot : {std::size_t{0}, std::size_t{0x2400}}) {
        Bytes image(boot, 0x18);
        const Bytes v = volume();
        image.insert(image.end(), v.begin(), v.end());
        const auto path = dir.path() / ("disk" + std::to_string(boot) + ".img");
        fs::write_file(path, image);
        const media::Source whole(path);
        const auto at = hfsplus::find(whole);
        CB_CHECK(at.has_value() && *at == boot);
        if (!at) return;
        hfsplus::HfsPlusVolume disk = hfsplus::HfsPlusVolume::open(whole.shifted(*at));
        CB_CHECK_EQ(disk.label(), std::string("Disk"));
        std::vector<std::string> names;
        for (const media::Entry& e : disk.files()) names.push_back(e.path);
        CB_CHECK(names == (std::vector<std::string>{"Apps", "Apps/pieces", "a:b", "a:b.rsrc"}));
        if (names.size() != 4) return;
        CB_CHECK(disk.files()[0].is_dir);
        CB_CHECK_EQ(disk.files()[1].when, std::string("2024-01-01 00:00"));
        const Bytes pieces = disk.read(disk.files()[1]);
        CB_CHECK_EQ(pieces.size(), 8 * kBlock + 10);
        for (std::size_t k = 0; k < 9; ++k) CB_CHECK_EQ(static_cast<int>(pieces[k * kBlock]), static_cast<int>(k < 8 ? 40 + 2 * k : 90));
        CB_CHECK(disk.read(disk.files()[2]) == Bytes(3, 60));
        CB_CHECK(disk.read(disk.files()[3]) == Bytes(5, 70));
        const auto said = formats::detect::identify(ByteView(image), "disk.img");
        CB_CHECK(said.size() == 1 && said[0].format == "disk image (HFS Plus)" && said[0].command == "media");
    }
});

CB_TEST("formats.hfsplus.damage_is_said", [] {
    const fs::ScopedTempDir dir("hfsplus-test");
    const auto open = [&](const Bytes& image) {
        fs::write_file(dir.path() / "bad.img", image);
        return hfsplus::HfsPlusVolume::open(media::Source(dir.path() / "bad.img"));
    };
    Bytes none = volume();
    put(none, 1024, 0, 2);
    CB_CHECK(!hfsplus::find(ByteView(none), none.size()).has_value());
    CB_CHECK_THROWS_AS(FormatError, open(none));
    Bytes far = volume();   // the catalog's blocks outside the volume
    put(far, 1024 + 272 + 16, 5000, 4);
    CB_CHECK_THROWS_AS(FormatError, open(far));
    Bytes wrong = volume();   // a record outside its node
    put(wrong, kCatalogAt * kBlock + 4096 - 2, 9, 2);
    CB_CHECK_THROWS_AS(FormatError, open(wrong));
    Bytes lost = volume();   // the ninth piece is nowhere: the other files are still read
    put(lost, kExtentsAt * kBlock + 24, 0, 4);
    hfsplus::HfsPlusVolume disk = open(lost);
    CB_CHECK_THROWS_AS(FormatError, disk.read(disk.files()[1]));
    CB_CHECK(disk.read(disk.files()[2]) == Bytes(3, 60));
});
