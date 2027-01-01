#include "formats/hfsplus.hpp"

#include <algorithm>
#include <bit>
#include <chrono>
#include <format>
#include <functional>
#include <set>
#include <string_view>

#include "core/error.hpp"
#include "core/text.hpp"

namespace cb::formats::hfsplus {

namespace {

constexpr std::string_view kReader = "hfsplus";
constexpr std::uint64_t kHeaderAt = 1024, kHeaderSize = 512, kSearched = 0x10000;
constexpr std::uint16_t kPlus = 0x482B, kCase = 0x4858;   // "H+", "HX"
constexpr std::uint32_t kRootParent = 1, kExtentsFile = 3, kCatalogFile = 4;
constexpr std::uint8_t kDataFork = 0x00, kResourceFork = 0xFF, kLeaf = 0xFF;
constexpr std::size_t kForkSize = 80, kFolderRecord = 88, kFileRecord = 248;
constexpr std::uint64_t kMostTreeBytes = 1ull << 30;

std::uint64_t big(ByteView b, std::size_t at, std::size_t width) {
    if (at > b.size() || b.size() - at < width) throw FormatError(kReader, at, "the volume's tables are cut short");
    std::uint64_t v = 0;
    for (std::size_t k = 0; k < width; ++k) v = v << 8 | b[at + k];
    return v;
}
std::uint16_t big16(ByteView b, std::size_t at) { return static_cast<std::uint16_t>(big(b, at, 2)); }
std::uint32_t big32(ByteView b, std::size_t at) { return static_cast<std::uint32_t>(big(b, at, 4)); }

std::vector<Run> runs_at(ByteView b, std::size_t at) {
    std::vector<Run> out;
    for (std::size_t k = 0; k < 8; ++k)
        if (const Run r{big32(b, at + 8 * k), big32(b, at + 8 * k + 4)}; r.count != 0) out.push_back(r);
    return out;
}

Fork fork_at(ByteView b, std::size_t at) { return {big(b, at, 8), runs_at(b, at + 16)}; }

// Whether a volume header that makes sense for `room` bytes is at the front of `b`.
bool header_fits(ByteView b, std::uint64_t room) {
    if (b.size() < kHeaderSize) return false;
    const std::uint16_t signature = big16(b, 0), version = big16(b, 2);
    const std::uint32_t block = big32(b, 40), blocks = big32(b, 44);
    return ((signature == kPlus && version == 4) || (signature == kCase && version == 5)) && block >= 512 && std::has_single_bit(block) && blocks != 0 &&
           std::uint64_t{block} * (blocks - 1) < room;
}

// A name as stored (UTF-16, high byte first). A '/' in one would read as a folder; the characters that are zero (the names of the volume's own folders) are left out.
std::string name_at(ByteView b, std::size_t at, std::size_t units) {
    Bytes low_first;
    for (std::size_t k = 0; k < units; ++k) {
        const std::uint16_t c = big16(b, at + 2 * k);
        if (c == 0) continue;
        low_first.push_back(static_cast<std::uint8_t>(c == '/' ? ':' : c & 0xFF));
        low_first.push_back(static_cast<std::uint8_t>(c >> 8));
    }
    return text::from_utf16le(low_first);
}

// Seconds since 1904, as "YYYY-MM-DD HH:MM".
std::string when_of(std::uint32_t seconds) {
    if (seconds == 0) return {};
    using namespace std::chrono;
    const sys_seconds at = sys_days{year{1904} / January / 1} + std::chrono::seconds{seconds};
    return std::format("{:%Y-%m-%d %H:%M}", time_point_cast<minutes>(at));
}

// Each record of the leaves of a B-tree, in order: its key (after the length) and its data.
void each_record(ByteView tree, const std::function<void(ByteView key, ByteView data)>& take) {
    if (tree.size() < 512) return;
    const std::uint32_t node_size = big16(tree, 32);
    if (node_size < 512 || !std::has_single_bit(node_size)) throw FormatError(kReader, 32, std::format("a tree with nodes of {} bytes", node_size));
    std::set<std::uint32_t> seen;
    for (std::uint32_t at = big32(tree, 24); at != 0 && seen.insert(at).second;) {
        const std::uint64_t from = std::uint64_t{at} * node_size;
        if (from + node_size > tree.size()) throw FormatError(kReader, from, "a tree's leaf is outside the tree");
        const ByteView node = tree.subspan(static_cast<std::size_t>(from), node_size);
        if (node[8] != kLeaf) throw FormatError(kReader, from, "a tree's leaf is another kind of node");
        const std::size_t records = big16(node, 10);
        if (14 + 2 * (records + 1) > node_size) throw FormatError(kReader, from, "a tree's node has too many records");
        for (std::size_t k = 0; k < records; ++k) {
            const std::size_t start = big16(node, node_size - 2 * (k + 1)), end = big16(node, node_size - 2 * (k + 2));
            if (start < 14 || end < start + 2 || end > node_size) throw FormatError(kReader, from, "a tree's record is outside its node");
            const ByteView record = node.subspan(start, end - start);
            const std::size_t key = big16(record, 0), data = (2 + key + 1) & ~std::size_t{1};
            if (data > record.size()) throw FormatError(kReader, from, "a tree's key is longer than its record");
            take(record.subspan(2, key), record.subspan(data));
        }
        at = big32(node, 0);
    }
}

}  // namespace

std::optional<std::uint64_t> find(ByteView front, std::uint64_t size) {
    for (std::uint64_t at = 0; at <= kSearched && at + kHeaderAt + kHeaderSize <= front.size(); at += 512)
        if (header_fits(front.subspan(static_cast<std::size_t>(at + kHeaderAt)), size - at)) return at;
    return std::nullopt;
}

std::optional<std::uint64_t> find(const media::Source& source) {
    if (source.offset() >= source.file_size()) return std::nullopt;
    return find(source.read(0, kSearched + kHeaderAt + kHeaderSize), source.file_size() - source.offset());
}

HfsPlusVolume HfsPlusVolume::open(media::Source source, std::string where) {
    HfsPlusVolume v(std::move(source));
    v.where_ = std::move(where);
    const Bytes h = v.source_.read(kHeaderAt, kHeaderSize);
    if (!header_fits(h, v.source_.file_size() - v.source_.offset())) throw FormatError(kReader, kHeaderAt, "no HFS Plus volume header");
    v.block_ = big32(h, 40);
    v.blocks_ = big32(h, 44);
    const auto field = [&](const char* name, std::int64_t n) { v.boot_.push_back({name, std::to_string(n), n}); };
    field("bytes per block", v.block_);
    field("blocks", v.blocks_);
    field("free blocks", big32(h, 48));
    field("files", big32(h, 32));
    field("folders", big32(h, 36));
    v.read_overflow(fork_at(h, 192));   // (the tree of overflowing extents has none itself)
    Fork catalog = fork_at(h, 272);
    v.complete(catalog, kCatalogFile, kDataFork, big32(h, 272 + 12));
    v.read_catalog(catalog);
    return v;
}

void HfsPlusVolume::read_overflow(const Fork& tree) {
    if (tree.size == 0) return;
    if (tree.size > kMostTreeBytes) throw FormatError(kReader, kExtentsFile, "the extents tree is too big");
    each_record(read_fork(tree), [&](ByteView key, ByteView data) {
        if (key.size() >= 10 && data.size() >= 64) overflow_[{big32(key, 2), key[0], big32(key, 6)}] = runs_at(data, 0);
    });
}

// Adds to a fork the runs past its first eight, until it has `blocks` blocks.
void HfsPlusVolume::complete(Fork& fork, std::uint32_t file, std::uint8_t which, std::uint32_t blocks) const {
    std::uint64_t have = 0;
    for (const Run& r : fork.runs) have += r.count;
    while (have < blocks) {
        const auto more = overflow_.find({file, which, static_cast<std::uint32_t>(have)});
        if (more == overflow_.end() || more->second.empty()) return;   // (read_fork says what is missing, when the file is read)
        for (const Run& r : more->second) {
            fork.runs.push_back(r);
            have += r.count;
        }
    }
}

void HfsPlusVolume::read_catalog(const Fork& tree) {
    if (tree.size > kMostTreeBytes) throw FormatError(kReader, kCatalogFile, "the catalog is too big");
    struct Item {
        media::Entry entry;
        std::uint32_t id = 0;
    };
    std::map<std::uint32_t, std::vector<Item>> inside;   // a folder's id -> what is in it, in the catalog's order
    std::uint32_t root = 0;
    each_record(read_fork(tree), [&](ByteView key, ByteView data) {
        if (key.size() < 6 || data.size() < 2) return;
        const std::uint32_t parent = big32(key, 0);
        const std::size_t units = big16(key, 4);
        const std::uint16_t type = big16(data, 0);
        if (type != 1 && type != 2) return;   // (a thread: the way back from an id to its name)
        if (data.size() < (type == 1 ? kFolderRecord : kFileRecord)) throw FormatError(kReader, kCatalogFile, "a catalog record is cut short");
        Item item;
        item.id = big32(data, 8);
        item.entry.path = name_at(key, 6, units);
        item.entry.when = when_of(big32(data, 16));
        item.entry.is_dir = type == 1;
        if (parent == kRootParent) {
            label_ = item.entry.path;
            root = item.id;
            return;
        }
        if (type == 1) {
            inside[parent].push_back(std::move(item));
            return;
        }
        const auto add_fork = [&](std::size_t at, std::uint8_t which, const char* suffix) {
            Item one = item;
            Fork fork = fork_at(data, at);
            complete(fork, item.id, which, big32(data, at + 12));
            one.entry.path += suffix;
            one.entry.size = fork.size;
            one.entry.start = forks_.size();
            forks_.push_back(std::move(fork));
            inside[parent].push_back(std::move(one));
        };
        add_fork(88, kDataFork, "");
        if (big(data, 88 + kForkSize, 8) != 0) add_fork(88 + kForkSize, kResourceFork, ".rsrc");
    });
    if (root == 0) throw FormatError(kReader, kCatalogFile, "the catalog has no root folder");
    std::set<std::uint32_t> entered;   // (a folder inside itself must end)
    const std::function<void(std::uint32_t, const std::string&)> walk = [&](std::uint32_t folder, const std::string& prefix) {
        const auto found = inside.find(folder);
        if (found == inside.end() || !entered.insert(folder).second) return;
        for (Item& item : found->second) {
            item.entry.path = prefix + item.entry.path;
            item.entry.short_name = item.entry.path;
            entries_.push_back(item.entry);
            if (item.entry.is_dir) walk(item.id, item.entry.path + "/");
        }
    };
    walk(root, "");
}

Bytes HfsPlusVolume::read_fork(const Fork& fork) const {
    Bytes out;
    for (const Run& r : fork.runs) {
        if (out.size() >= fork.size) break;
        if (std::uint64_t{r.first} + r.count > blocks_) throw FormatError(kReader, r.first, "a file's blocks are outside the volume");
        const std::uint64_t want = std::min<std::uint64_t>(std::uint64_t{r.count} * block_, fork.size - out.size());
        const Bytes part = source_.read(std::uint64_t{r.first} * block_, want);
        if (part.size() != want) throw FormatError(kReader, std::uint64_t{r.first} * block_, "the image ends inside a file");
        out.insert(out.end(), part.begin(), part.end());
    }
    if (out.size() != fork.size) throw FormatError(kReader, 0, std::format("a file of {} bytes has blocks for {} only", fork.size, out.size()));
    return out;
}

Bytes HfsPlusVolume::read(const media::Entry& entry) {
    if (entry.is_dir) return {};
    if (entry.start >= forks_.size()) throw UsageError("hfsplus: the entry is not of this volume");
    return read_fork(forks_[static_cast<std::size_t>(entry.start)]);
}

}  // namespace cb::formats::hfsplus
