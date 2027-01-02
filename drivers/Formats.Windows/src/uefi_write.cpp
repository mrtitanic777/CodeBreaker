// formats/uefi_write.cpp -- see uefi_write.hpp.
#include "formats/uefi_write.hpp"

#include <algorithm>
#include <format>
#include <span>
#include <tuple>
#include <utility>

#include "core/crypto.hpp"
#include "core/error.hpp"
#include "formats/deflate.hpp"
#include "formats/lzma.hpp"
#include "formats/uefi_parts.hpp"

namespace cb::formats::uefi {

using namespace parts;

namespace {

void put(Bytes& b, std::uint64_t at, std::uint64_t v, unsigned bytes) {
    for (unsigned k = 0; k < bytes; ++k) b.at(static_cast<std::size_t>(at + k)) = static_cast<std::uint8_t>(v >> (8 * k));
}
Bytes copy(ByteView d) { return Bytes(d.begin(), d.end()); }
void append(Bytes& b, ByteView more) { b.insert(b.end(), more.begin(), more.end()); }
bool all_are(ByteView d, std::uint8_t v) {
    return std::all_of(d.begin(), d.end(), [&](std::uint8_t b) { return b == v; });
}

// A replacement on its way down: `depth` packed sections are open already.
struct Edit {
    const Replacement* what;
    std::size_t depth = 0;
    bool packed() const { return depth < what->place.within.size(); }
    std::uint64_t at() const { return packed() ? what->place.within[depth] : what->place.from; }
    std::uint64_t to() const { return packed() ? at() + 1 : what->place.to; }
};
using Edits = std::span<const Edit>;

// Those in [from, to), which must not be cut by its borders. `edits` are in the order of their places.
Edits inside(Edits edits, std::uint64_t from, std::uint64_t to) {
    const auto first = std::ranges::find_if(edits, [&](const Edit& e) { return e.at() >= from; });
    const auto last = std::find_if(first, edits.end(), [&](const Edit& e) { return e.at() >= to; });
    for (const Edit& e : std::span(first, last))
        if (e.to() > to) throw FormatError(kReader, e.at(), "a place that is no part of the image");
    return edits.subspan(static_cast<std::size_t>(first - edits.begin()), static_cast<std::size_t>(last - first));
}

// `d`, which begins at `base`, with edits that lie in no structure below it.
Bytes spliced(ByteView d, std::uint64_t base, Edits edits) {
    Bytes out;
    std::uint64_t done = 0;
    for (const Edit& e : edits) {
        if (e.packed() || e.at() < base + done) throw FormatError(kReader, e.at(), "a place that is no part of the image");
        append(out, d.subspan(done, e.at() - base - done));
        append(out, e.what->data);
        done = e.to() - base;
    }
    append(out, d.subspan(done));
    return out;
}

class Writer {
public:
    // A volume of the same length, or (`in_chip` false) a longer one when its files need it.
    Bytes volume(ByteView v, std::uint64_t base, Edits edits, bool in_chip);
    Bytes sections(ByteView d, std::uint64_t base, Edits edits, bool in_chip);

private:
    Bytes file(ByteView f, std::size_t head, std::uint64_t base, Edits edits, bool in_chip);
    Bytes section(ByteView s, std::size_t head, std::uint64_t base, Edits edits, bool in_chip);
    Bytes packed(ByteView s, std::size_t head, std::uint64_t base, Edits edits);
};

// ---- packed sections ---------------------------------------------------------------------------------------------------------------

Bytes lzma_again(ByteView old, ByteView data) {
    const unsigned p = old[0];
    return lzma::compress_with_header(data, le32(old, 1), {p % 9, p / 9 % 5, p / 45});
}

Bytes Writer::packed(ByteView s, std::size_t head, std::uint64_t base, Edits edits) {
    std::vector<Edit> below(edits.begin(), edits.end());
    for (Edit& e : below) ++e.depth;
    std::ranges::stable_sort(below, {}, &Edit::at);
    const auto changed = [&](const Bytes& plain) { return sections(plain, 0, below, false); };
    const auto no_writer = [&](std::string_view method) {
        return UnsupportedError(kReader, base, std::format("a part is packed with {}, which CodeBreaker unpacks but does not pack", method));
    };
    if (s[3] == kCompression) {
        if (s[head + 4] != 2) throw no_writer("EFI compression");
        const ByteView data = s.subspan(head + 5);
        const Bytes now = changed(lzma::decompress_with_header(data));
        Bytes out = copy(s.first(head + 5));
        put(out, head, now.size(), 4);
        append(out, lzma_again(data, now));
        return out;
    }
    const std::string method = guid_at(s, head);
    const std::uint16_t data_at = le16(s, head + kGuid);
    const ByteView data = s.subspan(data_at);
    Bytes out = copy(s.first(data_at));
    if (method == kGuidLzma) {
        append(out, lzma_again(data, changed(lzma::decompress_with_header(data))));
    } else if (method == kGuidGzip) {
        append(out, deflate::compress(changed(deflate::inflate_all(data, deflate::Wrap::gzip).data), 9, deflate::Wrap::gzip));
    } else if (method == kGuidZlibAmd) {
        constexpr std::size_t kAmdHead = 0x100;   // (the security processor's header: the packed size at 14h)
        const ByteView old = slice(data, kAmdHead, le32(data, 0x14), kReader);
        const Bytes now = deflate::compress(changed(deflate::inflate_all(old).data), 9);
        append(out, data.first(kAmdHead));
        put(out, data_at + std::uint64_t{0x14}, now.size(), 4);
        append(out, now);
        append(out, data.subspan(kAmdHead + old.size()));
    } else {
        throw no_writer(method == kGuidLzmaX86 ? "LZMA's x86 filter" : method == kGuidTiano ? "Tiano compression" : std::string_view(method));
    }
    return out;
}

// ---- sections ----------------------------------------------------------------------------------------------------------------------

Bytes Writer::section(ByteView s, std::size_t head, std::uint64_t base, Edits edits, bool in_chip) {
    const std::uint8_t type = s[3];
    const ByteView body = s.subspan(head);
    Bytes out;
    if (edits.front().packed() && edits.front().at() == base) {
        out = packed(s, head, base, edits);
    } else if (type == kCompression) {   // (not compressed: the reader has gone through it)
        out = copy(s.first(head + 5));
        const Bytes now = sections(body.subspan(5), base + head + 5, edits, in_chip);
        put(out, head, now.size(), 4);
        append(out, now);
    } else if (type == kGuided) {
        const std::string method = guid_at(s, head);
        const std::uint16_t data_at = le16(s, head + kGuid);
        const Bytes now = sections(s.subspan(data_at), base + data_at, edits, in_chip);
        out = copy(s.first(data_at));
        if (method == kGuidCrc32 && data_at >= head + kGuid + 8) put(out, head + kGuid + 4, crypto::crc32(now), 4);
        else if ((le16(s, head + kGuid + 2) & 2) != 0) throw UnsupportedError(kReader, base, "a part is in a section that is signed or checked; it cannot be signed again");
        append(out, now);
    } else {
        std::uint64_t from = 0;   // (a volume may lie behind some bytes of alignment)
        while (type == kVolumeImage && from + kVolumeHead <= body.size() && from < 16 && !is_volume(body, from)) from += 4;
        const std::uint64_t at = base + head;
        const bool whole = !edits.front().packed() && edits.front().at() == at && edits.front().to() == base + s.size();
        out = copy(s.first(head));
        if (!whole && (type == kVolumeImage || type == kRawData) && is_volume(body, from)) {
            const ByteView v = clamped(body, from, le64(body, from + 32));
            append(out, body.first(from));
            append(out, volume(v, at + from, inside(edits, at + from, at + from + v.size()), in_chip));
            append(out, body.subspan(from + v.size()));
        } else {
            append(out, spliced(body, at, edits));
        }
    }
    if (head == 4 && out.size() >= 0xFFFFFF) throw UnsupportedError(kReader, base, "a section grew beyond 16 MB, which needs a longer header");
    if (head == 4) put(out, 0, out.size(), 3);
    else put(out, 4, out.size(), 4);
    return out;
}

Bytes Writer::sections(ByteView d, std::uint64_t base, Edits edits, bool in_chip) {
    Bytes out;
    for (std::uint64_t at = 0; at < d.size();) {
        const ByteView rest = d.subspan(at);
        std::size_t head = 4;
        std::uint64_t size = rest.size() >= 4 ? u24(rest, 0) : 0;
        if (size == 0xFFFFFF && rest.size() >= 8) {
            size = le32(rest, 4);
            head = 8;
        }
        if (size < head || size > rest.size()) {   // (no more sections, or a vendor's file that has none)
            append(out, spliced(rest, base + at, edits));
            return out;
        }
        const std::uint64_t end = std::min<std::uint64_t>(align_up(at + size, 4), d.size());
        const Edits mine = inside(edits, base + at, base + at + size);
        if (rest[3] == kVolumeImage && out.size() % 16 != at % 16) throw UnsupportedError(kReader, base + at, "a part before a volume changed its size, and the volume would lose its alignment");
        if (mine.empty()) {
            append(out, d.subspan(at, end - at));
        } else {
            append(out, section(d.subspan(at, size), head, base + at, mine, in_chip));
            if (end < d.size()) out.resize(static_cast<std::size_t>(align_up(out.size(), 4)));
        }
        edits = edits.subspan(mine.size());
        at = end;
    }
    if (!edits.empty()) throw FormatError(kReader, edits.front().at(), "a place that is no part of the image");
    return out;
}

// ---- files and volumes -------------------------------------------------------------------------------------------------------------

// The checksums of a file's header and data. The header's leaves out itself, the data's and the state.
void check_file(Bytes& f, std::size_t head) {
    std::uint8_t sum = 0;
    if ((f[19] & 0x40) != 0) {
        for (std::size_t k = head; k < f.size(); ++k) sum = static_cast<std::uint8_t>(sum + f[k]);
        f[17] = static_cast<std::uint8_t>(0 - sum);
    }
    sum = 0;
    for (std::size_t k = 0; k < head; ++k)
        if (k != 16 && k != 17 && k != 23) sum = static_cast<std::uint8_t>(sum + f[k]);
    f[16] = static_cast<std::uint8_t>(0 - sum);
}

Bytes Writer::file(ByteView f, std::size_t head, std::uint64_t base, Edits edits, bool in_chip) {
    const ByteView body = f.subspan(head);
    Bytes out = copy(f.first(head));
    const bool raw = f[18] == kRaw;
    if (raw && is_volume(body, 0) && (edits.front().packed() || edits.front().to() != base + f.size())) {
        const ByteView v = clamped(body, 0, le64(body, 32));
        append(out, volume(v, base + head, inside(edits, base + head, base + head + v.size()), in_chip));
        append(out, body.subspan(v.size()));
    } else {
        append(out, raw ? spliced(body, base + head, edits) : sections(body, base + head, edits, in_chip));
    }
    if (head == kFileHead && out.size() > 0xFFFFFF) throw UnsupportedError(kReader, base, "a file grew beyond 16 MB, which needs a longer header");
    if (head == kFileHead) put(out, 20, out.size(), 3);
    else put(out, kFileHead, out.size(), 8);
    check_file(out, head);
    return out;
}

// What a file's data must be aligned to in its volume.
std::uint64_t alignment(std::uint8_t attributes) {
    static constexpr std::uint8_t kSmall[] = {0, 4, 7, 9, 10, 12, 15, 16};
    const unsigned k = attributes >> 3 & 7;
    return std::uint64_t{1} << ((attributes & 2) != 0 ? 17 + k : kSmall[k]);
}

// A file of `size` bytes that holds nothing.
Bytes pad_file(std::uint64_t size, std::uint8_t erased, std::uint8_t revision) {
    Bytes f(static_cast<std::size_t>(size), erased);
    std::fill_n(f.begin(), kGuid, std::uint8_t{0xFF});
    f[17] = revision == 1 ? 0x5A : 0xAA;
    f[18] = kPad;
    f[19] = 0;
    f[23] = erased == 0xFF ? 0xF8 : 0x07;   // (written in full)
    put(f, 20, size, 3);
    check_file(f, kFileHead);
    return f;
}

Bytes Writer::volume(ByteView v, std::uint64_t base, Edits edits, bool in_chip) {
    const std::uint8_t erased = (le32(v, 44) & 0x800) != 0 ? 0xFF : 0, revision = v[55];
    const std::uint16_t head = le16(v, 48), extended = le16(v, 52);
    const std::string system = guid_at(v, kGuid);
    std::uint64_t start = head;
    if (revision == 2 && extended != 0) start = std::max<std::uint64_t>(start, extended + std::uint64_t{get<std::uint32_t>(v, extended + kGuid, kReader)});
    start = align_up(start, 8);

    struct Part {
        std::uint64_t at, size;
        std::size_t head;
        bool pad;
        Bytes now;   // empty when it is as it was
    };
    std::vector<Part> files;
    std::uint64_t at = start;
    while (at < v.size()) {
        const ByteView rest = v.subspan(at);
        if (rest.size() < kFileHead || all_are(rest.first(kFileHead), erased)) break;
        const std::size_t file_head = (rest[19] & 1) != 0 && system == kFfs3 && rest.size() >= kLargeFileHead ? kLargeFileHead : kFileHead;
        const std::uint64_t size = file_head == kLargeFileHead ? le64(rest, kFileHead) : u24(rest, 20);
        if (size < file_head || size > rest.size()) break;
        files.push_back({at, size, file_head, rest[18] == kPad, {}});
        at = align_up(at + size, 8);
    }
    at = std::min<std::uint64_t>(at, v.size());
    const std::uint64_t files_end = at;
    const bool free_behind = all_are(v.subspan(at), erased);

    Bytes out = copy(v);
    bool moves = false;
    std::size_t taken = 0;
    for (std::size_t k = 0; k < files.size(); ++k) {
        Part& f = files[k];
        const Edits mine = inside(edits, base + f.at, base + f.at + f.size);
        if (mine.empty()) continue;
        taken += mine.size();
        f.now = file(v.subspan(f.at, f.size), f.head, base + f.at, mine, in_chip);
        if (f.now.size() == f.size) {
            std::ranges::copy(f.now, out.begin() + static_cast<std::ptrdiff_t>(f.at));
            continue;
        }
        if (!in_chip) {
            moves = true;
            continue;
        }
        // in the chip: up to the next file that holds something, or to the end when there is only free room
        std::size_t next = k + 1;
        while (next < files.size() && files[next].pad) ++next;
        const bool last = next == files.size();
        const std::uint64_t limit = !last ? files[next].at : free_behind ? v.size() : files_end, end = f.at + f.now.size(), aligned = std::min(align_up(end, 8), limit);
        if (end > limit || (!last && limit - aligned != 0 && limit - aligned < kFileHead) || (last && !free_behind && limit - aligned != 0 && limit - aligned < kFileHead))
            throw FormatError(kReader, base + f.at, std::format("the changed part does not fit: its file needs {} bytes, and there are {} up to the next one", f.now.size(), limit - f.at));
        std::ranges::copy(f.now, out.begin() + static_cast<std::ptrdiff_t>(f.at));
        std::fill(out.begin() + static_cast<std::ptrdiff_t>(end), out.begin() + static_cast<std::ptrdiff_t>(limit), erased);
        if (!(last && free_behind))
            for (std::uint64_t from = aligned; from < limit;) {   // (a padding file's size has three bytes)
                std::uint64_t size = std::min<std::uint64_t>(limit - from, 0xFFFFF8);
                if (const std::uint64_t left = limit - from - size; left != 0 && left < kFileHead) size -= kFileHead;
                std::ranges::copy(pad_file(size, erased, revision), out.begin() + static_cast<std::ptrdiff_t>(from));
                from += size;
            }
    }
    if (taken != edits.size()) {   // (data in a volume that has no files)
        for (const Edit& e : edits)
            if (e.packed() || e.what->data.size() != e.to() - e.at() || taken != 0) throw UnsupportedError(kReader, e.at(), "a part outside the files of its volume must keep its size");
        return spliced(v, base, edits);
    }
    if (moves) {
        if (!free_behind) throw UnsupportedError(kReader, base + files_end, "there is data behind the last file, and the files cannot move");
        out.resize(static_cast<std::size_t>(start));
        bool moved = false;
        for (const Part& f : files) {
            if (moved && f.pad) continue;   // (they are made anew where they are needed)
            if (moved && v[f.at + 18] == 0x03) throw UnsupportedError(kReader, base + f.at, "the start code (SEC) cannot move");
            const std::uint64_t align = moved ? alignment(v[f.at + 19]) : 1;
            std::uint64_t to = align_up(out.size(), 8);
            out.resize(static_cast<std::size_t>(to), erased);
            while ((to + f.head) % align != 0 || (to != out.size() && to - out.size() < kFileHead)) to += 8;
            if (to != out.size()) append(out, pad_file(to - out.size(), erased, revision));
            append(out, f.now.empty() ? v.subspan(f.at, f.size) : ByteView(f.now));
            moved = moved || (!f.now.empty() && f.now.size() != f.size);
        }
        // as long as it was, or some blocks longer
        std::uint64_t length = v.size();
        if (out.size() > length) {
            const std::uint64_t block = get<std::uint32_t>(v, 60, kReader);
            if (head != 72 || block == 0 || std::uint64_t{le32(v, 56)} * block != v.size()) throw UnsupportedError(kReader, base, "a volume must grow, and its map of blocks is of a kind that is not written");
            length = align_up(out.size(), block);
            put(out, 32, length, 8);
            put(out, 56, length / block, 4);
        }
        out.resize(static_cast<std::size_t>(length), erased);
    }
    // the bytes in use, when the extended header says them
    if (revision == 2 && extended != 0) {
        const std::uint64_t end = extended + std::uint64_t{le32(out, extended + kGuid)};
        for (std::uint64_t e = extended + kGuid + 4; e + 8 <= end && le16(out, e) >= 4; e += le16(out, e)) {
            if (le16(out, e + 2) != 3) continue;
            std::uint64_t used = out.size();
            while (used > 0 && out[static_cast<std::size_t>(used - 1)] == erased) --used;
            put(out, e + 4, std::max<std::uint64_t>(le32(out, e + 4), align_up(used, 8)), 4);
        }
    }
    put(out, 50, 0, 2);
    std::uint16_t sum = 0;
    for (std::size_t k = 0; k < head; k += 2) sum = static_cast<std::uint16_t>(sum + le16(out, k));
    put(out, 50, static_cast<std::uint16_t>(0 - sum), 2);
    return out;
}

// ---- the whole image ---------------------------------------------------------------------------------------------------------------

// The stored form of a program with a TE header. What TE leaves out of the headers cannot be changed.
Bytes te_again(ByteView old, const Bytes& pe) {
    constexpr std::size_t kTeHead = 40;
    const std::uint16_t left_out = get<std::uint16_t>(old, 6, kReader);
    Bytes te = copy(old.first(kTeHead));
    if (pe.size() > left_out) append(te, ByteView(pe).subspan(left_out));
    if (te.size() == old.size() && pe_of_te(te) == pe) return te;
    throw UnsupportedError(kReader, 0, "a program is stored with a TE header, and its size or its PE headers were changed; only what lies behind them can be");
}

// Every part with data, in order.
struct Leaf {
    ByteView data;
    const std::optional<Place>* place;
};
void leaves(const Node& n, std::vector<Leaf>& out) {
    if (n.kind != Kind::Padding && !n.data.empty()) out.push_back({n.data, &n.place});
    for (const Node& c : n.children) leaves(c, out);
}
std::vector<Leaf> leaves(const Image& image) {
    std::vector<Leaf> out;
    for (const Node& n : image.nodes) leaves(n, out);
    for (const Program& p : image.programs)
        if (p.place) out.push_back({p.data, &p.place});
    return out;
}

bool same_place(const Place& a, const Place& b) { return a.within == b.within && a.from == b.from && a.to == b.to; }

}  // namespace

Rewritten rewrite(ByteView chip, std::vector<Replacement> parts) {
    Rewritten out{copy(chip), {}};
    if (parts.empty()) return out;
    const Image before = read(chip);
    for (const Node& n : before.nodes)
        if (n.kind == Kind::Capsule && n.name.find("signed") != std::string::npos)
            throw UnsupportedError(kReader, 0, "the file is an update its maker signed; a changed one would be refused. Take the chip's image out of it first");
    const std::vector<Leaf> old = leaves(before);

    // what each leaf must be afterwards
    std::vector<Bytes> wanted(old.size());
    for (Replacement& r : parts) {
        const auto it = std::ranges::find_if(old, [&](const Leaf& l) { return *l.place && same_place(**l.place, r.place); });
        if (it == old.end()) throw FormatError(kReader, r.place.from, "a place that is no part of the image");
        if (r.data.empty()) throw UnsupportedError(kReader, r.place.from, "a part cannot be emptied");
        if (r.place.fixed_size && r.data.size() != r.place.to - r.place.from) throw UnsupportedError(kReader, r.place.from, "a store of variables must keep its size");
        wanted[static_cast<std::size_t>(it - old.begin())] = r.data;
    }
    for (Replacement& r : parts) {
        if (!r.place.te) continue;
        // (the TE bytes themselves: through the packed sections again)
        Bytes level;
        ByteView d = chip;
        for (const std::uint64_t at : r.place.within) {
            const ByteView s = d.subspan(at);
            const std::size_t head = u24(s, 0) == 0xFFFFFF ? 8 : 4;
            const ByteView body = s.subspan(head);
            Bytes next;
            if (s[3] == kCompression) next = lzma::decompress_with_header(body.subspan(5));
            else if (const ByteView data = s.subspan(le16(s, head + kGuid)); guid_at(s, head) == kGuidLzma) next = lzma::decompress_with_header(data);
            else if (guid_at(s, head) == kGuidZlibAmd) next = deflate::inflate_all(slice(data, 0x100, le32(data, 0x14), kReader)).data;
            else if (guid_at(s, head) == kGuidGzip) next = deflate::inflate_all(data, deflate::Wrap::gzip).data;
            else throw UnsupportedError(kReader, at, "a part is packed by a method CodeBreaker does not pack");
            level = std::move(next);
            d = level;
        }
        r.data = te_again(d.subspan(r.place.from, r.place.to - r.place.from), r.data);
    }

    std::vector<Edit> edits;
    for (const Replacement& r : parts) edits.push_back({&r, 0});
    std::ranges::stable_sort(edits, {}, &Edit::at);
    Writer writer;
    std::size_t done = 0;
    for (const Node& n : before.nodes) {
        if (n.kind != Kind::Volume) continue;
        const Edits mine = inside(edits, n.offset, n.offset + n.size);
        if (mine.empty()) continue;
        const Bytes v = writer.volume(chip.subspan(n.offset, n.size), n.offset, mine, true);
        std::ranges::copy(v, out.image.begin() + static_cast<std::ptrdiff_t>(n.offset));
        done += mine.size();
    }
    if (done != edits.size()) throw UnsupportedError(kReader, 0, "a part outside the firmware volumes cannot be changed");

    // read again: what was asked for, and nothing else
    const Image after = read(out.image);
    const std::vector<Leaf> now = leaves(after);
    bool right = now.size() == old.size() && after.problems == before.problems && after.volumes == before.volumes && after.files == before.files;
    for (std::size_t k = 0; right && k < old.size(); ++k) right = std::ranges::equal(now[k].data, wanted[k].empty() ? old[k].data : ByteView(wanted[k]));
    if (!right) throw FormatError(kReader, 0, "the image that was made does not read back as it should (a changed part may not be of its old kind); it is not written");

    for (const amd_psp::Directory& d : before.psp)
        for (const amd_psp::Entry& e : d.entries) {
            const auto from = static_cast<std::size_t>(std::min<std::uint64_t>(e.offset, chip.size()));
            const std::size_t size = static_cast<std::size_t>(std::min<std::uint64_t>(e.size, chip.size() - from));
            if (!e.present || std::ranges::equal(chip.subspan(from, size), ByteView(out.image).subspan(from, size))) continue;
            std::string line = std::format("the change is in a part AMD's security processor loads (entry {:02X}h at {:X}h): a processor locked to its maker's key will not start it", e.type, e.offset);
            if (std::ranges::find(out.warnings, line) == out.warnings.end()) out.warnings.push_back(std::move(line));
        }
    for (const Replacement& r : parts)
        if (r.place.within.empty() && r.place.te) out.warnings.push_back(std::format("the program at {:X}h runs from the chip at its address: it must be linked for it", r.place.from));
    return out;
}

}  // namespace cb::formats::uefi
