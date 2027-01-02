// formats/ne.cpp -- the NE reader (ne.hpp).
#include "formats/ne.hpp"

#include <algorithm>
#include <format>
#include <map>
#include <set>
#include <unordered_set>

#include "core/fs.hpp"
#include "core/io.hpp"
#include "formats/format_builtin.hpp"
#include "formats/read.hpp"

namespace cb::formats::ne {

namespace eng = cb::formats::engine;

namespace {

constexpr std::string_view kReader = "ne";

std::uint16_t u16(ByteView d, std::uint64_t off) { return get<std::uint16_t>(d, off, kReader); }
std::uint32_t u32(ByteView d, std::uint64_t off) { return get<std::uint32_t>(d, off, kReader); }
std::uint8_t u8(ByteView d, std::uint64_t off) { return get<std::uint8_t>(d, off, kReader); }

// value << shift for a stored offset counted in alignment units; FormatError when the result would not fit 63 bits
// (a damaged shift).
std::uint64_t shift_left(std::uint64_t value, std::uint64_t shift) {
    if (value == 0) return 0;
    if (shift >= 63 || value > (std::uint64_t{INT64_MAX} >> shift)) throw FormatError(kReader, 0, "alignment shift overflows");
    return value << shift;
}

// A length-prefixed string at `off` (a byte count, then the bytes), latin1 decoded; strict.
std::string pascal_string(ByteView d, std::uint64_t off) {
    const std::uint8_t len = u8(d, off);
    return text::from_latin1(clamped(d, off + 1, len));
}

}  // namespace

const char* resource_type_name(std::uint16_t id) {
    switch (id) {
        case 1: return "CURSOR";
        case 2: return "BITMAP";
        case 3: return "ICON";
        case 4: return "MENU";
        case 5: return "DIALOG";
        case 6: return "STRING";
        case 7: return "FONTDIR";
        case 8: return "FONT";
        case 9: return "ACCELERATOR";
        case 10: return "RCDATA";
        case 11: return "MESSAGETABLE";
        case 12: return "GROUP_CURSOR";
        case 14: return "GROUP_ICON";
        case 16: return "VERSION";
        default: return nullptr;
    }
}

// ---- opening ---------------------------------------------------------------------------------------------

namespace {

// The module read through ne.fmt: the struct `Ne` at the header's offset, and the tables of one part ("names",
// "resources", "relocs") when a reader asks for it. A module embedded in a larger file, or of a boot image, tells the
// description where its segments' data starts ($base) and where its overlay does ($overlay).
eng::Tree read_ne(ByteView data, std::uint64_t at, std::uint64_t base, std::optional<std::uint64_t> overlay, std::string_view part = {}) {
    eng::ReadOptions options;
    options.root = "Ne";
    options.at = at;
    options.keep_source = false;   // only read from
    options.vars["base"] = static_cast<std::int64_t>(base);
    options.vars["overlay"] = static_cast<std::int64_t>(overlay.value_or(0));
    if (!part.empty()) options.parts.insert(std::string(part));
    return eng::builtin().read("ne", data, options);
}

// A structure at any offset of the file, as its own root (a name table).
eng::Tree read_ne_struct(ByteView data, std::string_view root, std::uint64_t at) {
    eng::ReadOptions options;
    options.root = std::string(root);
    options.at = at;
    options.keep_source = false;
    return eng::builtin().read("ne", data, options);
}

std::string name_of(const eng::Node& entry, std::string_view child) {
    const eng::Node* n = entry.child(child);
    return n ? text::from_latin1(as_bytes(n->text)) : std::string();
}

}  // namespace

Module Module::parse(Bytes data, std::uint64_t ne_offset) {
    Module m;
    m.data_ = std::move(data);
    m.ne_offset_ = ne_offset;
    const eng::Tree tree = read_ne(m.data_, ne_offset, 0, std::nullopt);
    const eng::Node& n = tree.root;
    Header& h = m.header_;
    h.linker_version = static_cast<std::uint8_t>(n.u("linker_version"));
    h.linker_revision = static_cast<std::uint8_t>(n.u("linker_revision"));
    h.entry_table_offset = static_cast<std::uint16_t>(n.u("entry_table_offset"));
    h.entry_table_length = static_cast<std::uint16_t>(n.u("entry_table_length"));
    h.crc = static_cast<std::uint32_t>(n.u("crc"));
    h.flags = static_cast<std::uint16_t>(n.u("flags"));
    h.autodata_segment = static_cast<std::uint16_t>(n.u("autodata_segment"));
    h.heap_size = static_cast<std::uint16_t>(n.u("heap_size"));
    h.stack_size = static_cast<std::uint16_t>(n.u("stack_size"));
    h.cs_ip = static_cast<std::uint32_t>(n.u("cs_ip"));
    h.ss_sp = static_cast<std::uint32_t>(n.u("ss_sp"));
    h.segment_count = static_cast<std::uint16_t>(n.u("segment_count"));
    h.module_ref_count = static_cast<std::uint16_t>(n.u("module_ref_count"));
    h.nonresident_size = static_cast<std::uint16_t>(n.u("nonresident_size"));
    h.segment_table = static_cast<std::uint16_t>(n.u("segment_table_offset"));
    h.resource_table = static_cast<std::uint16_t>(n.u("resource_table_offset"));
    h.resident_names_table = static_cast<std::uint16_t>(n.u("resident_names_offset"));
    h.module_ref_table = static_cast<std::uint16_t>(n.u("module_ref_offset"));
    h.imported_names_table = static_cast<std::uint16_t>(n.u("imported_names_offset"));
    h.nonresident_offset = static_cast<std::uint32_t>(n.u("nonresident_offset"));
    h.movable_entries = static_cast<std::uint16_t>(n.u("movable_entries"));
    h.alignment_shift = static_cast<std::uint16_t>(n.u("shift"));   // a stored 0 means 9
    h.resource_segments = static_cast<std::uint16_t>(n.u("resource_segments"));
    h.target_os = static_cast<std::uint8_t>(n.u("target_os"));
    if (h.segment_table >= 0x40) {   // the field is there when the segment table leaves room for it
        const eng::Node& v = n.get("expected_windows_version");
        if (v.kind != eng::Kind::Int) throw TruncatedError(kReader, ne_offset + 0x3E, 2, 0);
        h.expected_windows_version = static_cast<std::uint16_t>(v.value);
    }
    return m;
}

Module Module::open(Bytes data) {
    if (!starts_with(data, 0, "MZ")) throw FormatError(kReader, 0, "not an MZ file");
    const std::uint64_t off = u32(data, 0x3C);  // e_lfanew is 4 bytes: a stub of 64 KB or more needs all of them
    return parse(std::move(data), off);
}

Module Module::open_file(const std::filesystem::path& file) { return open(fs::read_file(file)); }

Module Module::parse_boot_module(Bytes data, std::uint64_t ne_offset, std::uint64_t overlay_at) {
    Module m = parse(std::move(data), ne_offset);
    m.overlay_at_ = overlay_at;
    return m;
}

std::optional<Module> Module::try_open(ByteView data) {
    try {
        return open(Bytes(data.begin(), data.end()));
    } catch (const FormatError&) {  // probing: not an NE file, or its header is cut short
        return std::nullopt;
    }
}

// value << alignment shift (a stored offset counted in alignment units)
std::uint64_t Module::shifted(std::uint64_t value) const { return shift_left(value, header_.alignment_shift); }

// ---- names ---------------------------------------------------------------------------------------------

std::vector<Name> Module::read_name_table(std::uint64_t p) const {
    std::vector<Name> out;
    if (p >= data_.size()) return out;
    const eng::Tree tree = read_ne_struct(data_, "NameTable", p);
    for (const eng::Node& e : tree.root.get("names").children)
        if (e.u("length") != 0) out.push_back({name_of(e, "name"), static_cast<std::uint16_t>(e.u("ordinal"))});
    return out;
}

std::vector<Name> Module::resident_names() const {
    return read_name_table(ne_offset_ + header_.resident_names_table);
}

std::vector<Name> Module::nonresident_names() const {
    if (overlay_at_) {  // in the overlay, at the header's offset counted in alignment units
        if (!header_.nonresident_offset || *overlay_at_ >= data_.size()) return {};
        return read_name_table(*overlay_at_ + shifted(header_.nonresident_offset));
    }
    if (!header_.nonresident_offset) return {};
    return read_name_table(header_.nonresident_offset);
}

std::string Module::module_name() const {
    auto names = resident_names();
    return names.empty() ? "SELF" : names.front().name;
}

std::vector<std::string> Module::module_refs() const {
    std::vector<std::string> names;
    const std::uint64_t table = ne_offset_ + header_.module_ref_table;
    const std::uint64_t imported = ne_offset_ + header_.imported_names_table;
    const eng::Tree tree = read_ne(data_, ne_offset_, base_, overlay_at_, "names");
    const eng::Node* refs = tree.root.find("module_refs");
    const std::size_t have = refs ? refs->children.size() : 0;
    if (have < header_.module_ref_count) throw TruncatedError(kReader, table + 2 * std::uint64_t{have}, 2, 0);
    for (std::uint32_t i = 0; i < header_.module_ref_count; ++i) {
        const eng::Node& ref = refs->children[i];
        if (const eng::Node* name = ref.child("name")) names.push_back(name_of(*name, "text"));
        else names.push_back(pascal_string(data_, imported + ref.u("offset")));   // (a name cut short by the end of the file: what is there)
    }
    return names;
}

std::string Module::imported_name(std::uint64_t offset) const {
    const std::uint64_t at = ne_offset_ + header_.imported_names_table + offset;
    if (at >= data_.size()) return "?";  // out-of-range import-name offset
    return pascal_string(data_, at);
}

// ---- segments, relocations, entries, resources -----------------------------------------------------------

std::vector<Segment> Module::segments() const {
    std::vector<Segment> segs;
    const eng::Tree tree = read_ne(data_, ne_offset_, base_, overlay_at_);
    const eng::Node* table = tree.root.find("segments");
    const std::size_t have = table ? table->children.size() : 0;
    if (have < header_.segment_count)
        throw TruncatedError(kReader, ne_offset_ + header_.segment_table + 8 * std::uint64_t{have}, 8, 0);
    for (std::uint32_t i = 0; i < header_.segment_count; ++i) {
        const eng::Node& n = table->children[i];
        if (n.u("sector")) (void)shifted(n.u("sector"));   // a damaged alignment shift
        Segment s;
        s.index = static_cast<std::uint16_t>(i + 1);
        s.file_offset = n.u("file_offset");
        s.length = static_cast<std::uint32_t>(n.u("byte_length"));
        s.flags = static_cast<std::uint16_t>(n.u("flags"));
        s.min_alloc = n.u("min_alloc") ? static_cast<std::uint32_t>(n.u("min_alloc")) : 0x10000u;
        segs.push_back(s);
    }
    return segs;
}

std::vector<Relocation> Module::relocations(const Segment& seg) const {
    std::vector<Relocation> recs;
    if (!(seg.flags & kRelocInfo)) return recs;
    // A relocated segment base does not relocate its reloc table, so the count can be garbage: then there is
    // nothing to read rather than an error.
    const std::uint64_t at = seg.file_offset + seg.length;
    if (at > data_.size()) return recs;
    eng::Tree tree;
    try {
        tree = read_ne_struct(data_, "SegmentRelocs", at);
    } catch (const FormatError&) {
        return recs;
    }
    for (const eng::Node& n : tree.root.get("records").children) {
        Relocation r;
        const std::uint8_t flags = static_cast<std::uint8_t>(n.u("flags"));
        const std::uint16_t b4 = static_cast<std::uint16_t>(n.u("b4")), b6 = static_cast<std::uint16_t>(n.u("b6"));
        switch (flags & 3) {
            case 0: r.target = InternalRef{static_cast<std::uint8_t>(b4 & 0xFF), b6}; break;
            case 1: r.target = ImportOrdinalRef{b4, b6}; break;
            case 2: r.target = ImportNameRef{b4, b6}; break;
            default: r.target = OsFixupRef{b4}; break;
        }
        r.offset = static_cast<std::uint16_t>(n.u("offset"));
        r.source = static_cast<std::uint8_t>(n.u("source") & 0x0F);
        r.flags = flags;
        recs.push_back(r);
    }
    return recs;
}

std::vector<InternalPlace> Module::internal_places(const Segment& seg) const {
    std::vector<InternalPlace> out;
    if (seg.file_offset == 0) return out;
    std::map<std::uint32_t, std::pair<std::uint32_t, std::uint32_t>> moveable;
    for (const Entry& e : entries())
        if (e.kind != Entry::Kind::Unused) moveable[e.ordinal] = {e.segment, e.offset};
    const std::size_t from = std::min<std::size_t>(seg.file_offset, data_.size());
    const ByteView bytes = ByteView(data_).subspan(from, std::min<std::size_t>(seg.length, data_.size() - from));
    const auto word = [&](std::uint32_t p) { return static_cast<std::uint32_t>(bytes[p]) | static_cast<std::uint32_t>(bytes[p + 1]) << 8; };
    for (const Relocation& r : relocations(seg)) {
        const auto* ref = std::get_if<InternalRef>(&r.target);
        if (ref == nullptr || (r.source != 2 && r.source != 3 && r.source != 5)) continue;
        std::pair<std::uint32_t, std::uint32_t> to{ref->segment, ref->entry};
        if (ref->segment == 0xFF) {
            const auto e = moveable.find(ref->entry);
            if (e == moveable.end()) continue;
            to = e->second;
        }
        std::uint32_t site = r.offset;
        for (int hops = 0; hops < 65536 && site + 1 < bytes.size(); ++hops) {
            const std::uint32_t next = word(site);
            if (r.source != 2) out.push_back({site, r.source, to.first, r.additive() ? (to.second + next) & 0xFFFF : to.second});
            else if (site >= 2) out.push_back({site - 2, r.source, to.first, word(site - 2)});
            if (r.additive() || next == 0xFFFF || next == site) break;
            site = next;
        }
    }
    return out;
}

std::vector<Entry> Module::entries() const {
    std::vector<Entry> out;
    const eng::Tree tree = read_ne(data_, ne_offset_, base_, overlay_at_);
    const eng::Node* table = tree.root.find("entry_table");
    if (!table) return out;
    std::uint32_t ordinal = 1;
    for (const eng::Node& bundle : table->children) {
        const std::uint64_t count = bundle.u("count");
        if (count == 0) break;
        const std::uint64_t kind = bundle.u("kind");
        if (kind == 0) {  // a run of unused ordinals
            for (std::uint64_t k = 0; k < count; ++k) out.push_back({ordinal++, Entry::Kind::Unused, 0, 0, 0});
        } else if (kind == 0xFF) {  // moveable: flags, INT 3F, segment, offset
            for (const eng::Node& e : bundle.get("moveable").children)
                out.push_back({ordinal++, Entry::Kind::Moveable, static_cast<std::uint8_t>(e.u("segment")), static_cast<std::uint8_t>(e.u("flags")),
                               static_cast<std::uint16_t>(e.u("offset"))});
        } else {  // fixed, in segment `kind`
            for (const eng::Node& e : bundle.get("fixed").children)
                out.push_back({ordinal++, Entry::Kind::Fixed, static_cast<std::uint8_t>(kind), static_cast<std::uint8_t>(e.u("flags")),
                               static_cast<std::uint16_t>(e.u("offset"))});
        }
    }
    return out;
}

std::vector<std::uint32_t> Module::export_ordinals() const {
    std::vector<std::uint32_t> out;
    for (const Entry& e : entries())
        if (e.kind != Entry::Kind::Unused) out.push_back(e.ordinal);
    return out;
}

std::string Module::resource_string(std::uint64_t table, std::uint64_t offset) const {
    return pascal_string(data_, table + offset);
}

std::vector<Resource> Module::resources() const {
    std::vector<Resource> out;
    if (header_.resource_table == header_.resident_names_table) return out;  // no resource table
    const std::uint64_t table_at = ne_offset_ + header_.resource_table;
    const eng::Tree tree = read_ne(data_, ne_offset_, base_, overlay_at_, "resources");
    const eng::Node* table = tree.root.find("resources");
    if (!table) throw TruncatedError(kReader, table_at, 2, table_at < data_.size() ? data_.size() - table_at : 0);
    const std::uint16_t shift = static_cast<std::uint16_t>(table->u("shift"));
    for (const eng::Node& type : table->get("types").children) {
        const std::uint16_t type_id = static_cast<std::uint16_t>(type.u("type_id"));
        if (type_id == 0) break;
        std::string type_name;
        std::optional<std::uint16_t> type_number;
        if (type_id & 0x8000) {
            type_number = static_cast<std::uint16_t>(type_id & 0x7fff);
            const char* n = resource_type_name(*type_number);
            type_name = n ? n : "#" + std::to_string(*type_number);
        } else if (const eng::Node* name = type.child("name")) {
            type_name = name_of(*name, "text");
        } else {
            type_name = resource_string(table_at, type_id);
        }
        for (const eng::Node& item : type.get("items").children) {
            Resource r;
            r.type = type_name;
            r.type_number = type_number;
            r.file_offset = shift_left(item.u("offset"), shift);
            r.length = shift_left(item.u("length"), shift);
            r.flags = static_cast<std::uint16_t>(item.u("flags"));
            const std::uint16_t rid = static_cast<std::uint16_t>(item.u("id"));
            if (rid & 0x8000) {
                r.id_number = static_cast<std::uint16_t>(rid & 0x7fff);
                r.id = "#" + std::to_string(*r.id_number);
            } else if (const eng::Node* name = item.child("name")) {
                r.id = name_of(*name, "text");
            } else {
                r.id = resource_string(table_at, rid);
            }
            if (overlay_at_ && !(r.flags & kPreload)) r.file_offset += *overlay_at_;
            out.push_back(std::move(r));
        }
    }
    return out;
}

// ---- modules inside larger files -----------------------------------------------------------------------

namespace {

// The module name of a plausible NE header at `i` (a capitalised name of 1 to 8 letters and digits after sane table
// offsets), or nullopt. A module with no segments (a font resource module) passes only when `segmentless` allows it.
std::optional<std::string> plausible_header(ByteView data, std::uint64_t i, bool segmentless) {
    if (i + 0x40 > data.size() || data[i] != 'N' || data[i + 1] != 'E') return std::nullopt;
    auto is_alpha = [](std::uint8_t c) { return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z'); };
    auto is_digit = [](std::uint8_t c) { return c >= '0' && c <= '9'; };
    const std::uint16_t nseg = u16(data, i + 0x1C), segtab = u16(data, i + 0x22), resnm = u16(data, i + 0x26);
    if (!((segmentless || 0 < nseg) && nseg < 255 && 0x40 <= segtab && segtab < 0x100 && segtab <= resnm && resnm < 0x1000 &&
          i + resnm < data.size()))
        return std::nullopt;
    const std::uint8_t len = data[i + resnm];
    const ByteView name = clamped(data, i + resnm + 1, len);
    const bool plausible = 0 < len && len <= 8 && !name.empty() && is_alpha(name[0]) &&
                           std::all_of(name.begin(), name.end(), [&](std::uint8_t c) { return (is_alpha(c) || is_digit(c)) && !(c >= 'a' && c <= 'z'); });
    return plausible ? std::optional<std::string>(text::from_latin1(name)) : std::nullopt;
}

}  // namespace

std::vector<std::pair<std::uint64_t, std::string>> embedded(ByteView data, std::uint64_t start) {
    std::vector<std::pair<std::uint64_t, std::string>> out;
    auto at = find(data, "NE", start);
    while (at && *at + 0x40 <= data.size()) {
        const std::uint64_t i = *at;
        if (std::optional<std::string> name = plausible_header(data, i, false)) out.emplace_back(i, std::move(*name));
        at = find(data, "NE", i + 2);
    }
    return out;
}

std::vector<std::pair<std::uint64_t, std::string>> boot_image_chain(ByteView resident) {
    std::vector<std::pair<std::uint64_t, std::string>> out;
    if (resident.size() < 0x40 || resident[0] != 'M' || resident[1] != 'Z') return out;
    std::uint64_t at = u32(resident, 0x3C);
    while (const std::optional<std::string> name = plausible_header(resident, at, true)) {
        out.emplace_back(at, *name);
        const std::uint64_t next = std::uint64_t{u16(resident, at + 0x08)} << 4;   // (the CRC field: the next header's paragraph)
        if (next <= at) break;
        at = next;
    }
    return out;
}

std::vector<std::pair<std::string, Module>> open_boot_image(ByteView resident, ByteView overlay) {
    std::vector<std::pair<std::string, Module>> out;
    Bytes both(resident.begin(), resident.end());
    append(both, overlay);
    // the chain finds every module, a font module without segments too; a scan for headers adds any the chain missed
    std::map<std::uint64_t, std::string> headers;
    for (const auto& [offset, name] : boot_image_chain(resident)) headers.emplace(offset, name);
    for (const auto& [offset, name] : embedded(resident)) headers.emplace(offset, name);
    std::unordered_set<std::string> seen;  // membership only
    for (const auto& [offset, name] : headers) {
        if (!seen.insert(name).second) continue;
        out.emplace_back(name, Module::parse_boot_module(both, offset, resident.size()));
    }
    return out;
}

namespace {

void pad_paragraph(Bytes& b) { b.resize((b.size() + 15) & ~std::size_t{15}, 0); }
void put16(Bytes& b, std::uint64_t at, std::uint64_t v) {
    if (v > 0xFFFF) throw FormatError(kReader, at, "boot image is too large for 16-bit paragraph numbers");
    b.at(at) = static_cast<std::uint8_t>(v);
    b.at(at + 1) = static_cast<std::uint8_t>(v >> 8);
}
void put32(Bytes& b, std::uint64_t at, std::uint32_t v) {
    put16(b, at, v & 0xFFFF);
    put16(b, at + 2, v >> 16);
}

}  // namespace

BootImage fuse_boot_image(ByteView resident, ByteView overlay, const std::vector<Bytes>& modules) {
    const auto chain = boot_image_chain(resident);
    if (chain.empty()) throw FormatError(kReader, 0, "not a Windows 1.x boot image: no chain of module headers");
    BootImage image;
    const std::uint64_t first = chain.front().first;
    image.resident.assign(resident.begin(), resident.begin() + static_cast<std::ptrdiff_t>(first));
    const std::uint64_t head = std::min<std::uint64_t>(std::uint64_t{u16(resident, first + 0x2C)} << 4, overlay.size());
    image.overlay.assign(overlay.begin(), overlay.begin() + static_cast<std::ptrdiff_t>(head));
    std::vector<std::uint64_t> headers;
    for (const Bytes& file : modules) {
        const Module m = Module::open(file);
        const Header& h = m.header();
        const ByteView d = m.data();
        const std::uint64_t o = m.ne_offset();
        Bytes hd(d.begin() + static_cast<std::ptrdiff_t>(o), d.begin() + static_cast<std::ptrdiff_t>(m.tables_end()));
        const std::uint64_t at = image.resident.size();
        headers.push_back(at);
        image.resident.insert(image.resident.end(), hd.begin(), hd.end());   // (in place: written again once its offsets are known)
        pad_paragraph(image.resident);
        put16(hd, 0x32, 4);
        put32(hd, 0x2C, static_cast<std::uint32_t>(image.overlay.size() >> 4));
        const ByteView nonresident = clamped(d, h.nonresident_offset, h.nonresident_size);
        image.overlay.insert(image.overlay.end(), nonresident.begin(), nonresident.end());
        pad_paragraph(image.overlay);
        // segments
        const std::uint64_t table = h.segment_table;
        const auto segs = m.segments();
        const bool program = (h.flags & 0x8000) == 0;
        const auto bytes_of = [&](const Segment& s, std::uint32_t grow) {
            Bytes b;
            if (!s.file_offset) return b;
            const ByteView data = clamped(d, s.file_offset, s.length);
            b.assign(data.begin(), data.end());
            if (grow > b.size()) b.resize(grow, 0);
            if (s.flags & kRelocInfo) {
                const std::uint64_t end = s.file_offset + s.length;
                const ByteView relocs = clamped(d, end, 2 + 8 * std::uint64_t{u16(d, end)});
                b.insert(b.end(), relocs.begin(), relocs.end());
            }
            return b;
        };
        std::vector<std::uint16_t> flags(segs.size());
        for (std::size_t i = 0; i < segs.size(); ++i) {
            flags[i] = segs[i].flags;
            if (program && segs[i].is_data() && (flags[i] & kPreload)) flags[i] |= 0xF000;
            put16(hd, table + 8 * i + 4, flags[i]);
        }
        const auto discardable = [&](std::size_t i) { return (flags[i] & (kPreload | kDiscardable)) == (kPreload | kDiscardable); };
        // (a copy's length is the module's own minimum allocation, when that is more)
        const auto grown = [&](std::size_t i) { return discardable(i) && segs[i].min_alloc > segs[i].length && segs[i].min_alloc <= 0xFFFF ? segs[i].min_alloc : 0u; };
        for (std::size_t i = 0; i < segs.size(); ++i) {
            if (!(flags[i] & kPreload)) continue;
            if (const std::uint32_t g = grown(i)) put16(hd, table + 8 * i + 2, g);
            const Bytes b = bytes_of(segs[i], grown(i));
            put16(hd, table + 8 * i, b.empty() ? 0 : image.resident.size() >> 4);
            image.resident.insert(image.resident.end(), b.begin(), b.end());
            pad_paragraph(image.resident);
        }
        for (std::size_t i = 0; i < segs.size(); ++i) {
            if ((flags[i] & kPreload) && !discardable(i)) continue;
            const Bytes b = bytes_of(segs[i], grown(i));
            put16(hd, table + 8 * i + ((flags[i] & kPreload) ? 6 : 0), b.empty() ? 0 : image.overlay.size() >> 4);
            image.overlay.insert(image.overlay.end(), b.begin(), b.end());
            pad_paragraph(image.overlay);
        }
        // resources
        if (h.resource_table != h.resident_names_table) {
            const std::uint64_t rt = h.resource_table;
            const unsigned shift = u16(hd, rt);
            std::vector<std::uint64_t> entries;
            for (std::uint64_t p = rt + 2; u16(hd, p) != 0;) {
                const std::uint16_t count = u16(hd, p + 2);
                p += 8;
                for (std::uint16_t k = 0; k < count; ++k, p += 12) entries.push_back(p);
            }
            std::vector<Bytes> data;
            for (const std::uint64_t e : entries) {
                const ByteView b = clamped(d, std::uint64_t{u16(hd, e)} << shift, std::uint64_t{u16(hd, e + 2)} << shift);
                data.emplace_back(b.begin(), b.end());
                put16(hd, e + 2, (data.back().size() + 15) >> 4);   // (in paragraphs, as the image's alignment is)
            }
            put16(hd, rt, 4);
            const auto put_at = [&](Bytes& into, std::uint64_t field, const Bytes& b) {
                put16(hd, field, into.size() >> 4);
                into.insert(into.end(), b.begin(), b.end());
                pad_paragraph(into);
            };
            for (std::size_t k = 0; k < entries.size(); ++k)
                if (u16(hd, entries[k] + 4) & kPreload) put_at(image.resident, entries[k], data[k]);
            for (std::size_t k = 0; k < entries.size(); ++k) put_at(image.overlay, entries[k] + ((u16(hd, entries[k] + 4) & kPreload) ? 8 : 0), data[k]);
        }
        std::copy(hd.begin(), hd.end(), image.resident.begin() + static_cast<std::ptrdiff_t>(at));
    }
    // the record that ends the chain, after the last module
    const std::uint64_t last = chain.back().first, end = std::uint64_t{u16(resident, last + 8)} << 4;
    if (end > last && end < resident.size()) {
        headers.push_back(image.resident.size());
        image.resident.insert(image.resident.end(), resident.begin() + static_cast<std::ptrdiff_t>(end), resident.end());
    } else {
        headers.push_back(0);
    }
    for (std::size_t k = 0; k + 1 < headers.size(); ++k) put32(image.resident, headers[k] + 8, static_cast<std::uint32_t>(headers[k + 1] >> 4));
    // the stub's size (WIN.COM reads it)
    const std::size_t size = image.resident.size();
    put16(image.resident, 2, size % 512);
    put16(image.resident, 4, (size + 511) / 512);
    return image;
}

bool is_32bit(const Header& header, std::uint32_t segment_flags) {
    return (segment_flags & 0x2000) != 0 && header.linker_version >= 5 && header.expected_windows_version.value_or(0) >= 0x0300;
}

bool before_windows3(const Header& header) { return header.linker_version < 5; }
bool is_32bit_code(const Header& header, const Segment& segment) { return !segment.is_data() && is_32bit(header, segment.flags); }

std::string boot_module_file_name(const Module& module) {
    // Windows' own system libraries ship as .EXE files (KERNEL.EXE, GDI.EXE, USER.EXE, MSDOSD.EXE), the other libraries of a boot image
    // are its device drivers (SYSTEM, KEYBOARD, MOUSE, DISPLAY, SOUND, COMM: .DRV), a module of resources alone is a font file (.FON)
    static const std::set<std::string, std::less<>> kSystemLibraries = {"KERNEL", "GDI", "USER", "MSDOSD"};
    const std::string name = module.module_name();
    const char* extension = ".EXE";
    if (module.header().segment_count == 0)
        extension = ".FON";
    else if ((module.header().flags & 0x8000) != 0 && !kSystemLibraries.contains(name))
        extension = ".DRV";
    return name + extension;
}

std::vector<std::pair<std::string, Module>> open_boot_image_files(const std::filesystem::path& resident,
                                                                  const std::optional<std::filesystem::path>& overlay) {
    std::optional<std::filesystem::path> ovl = overlay;
    if (!ovl) {
        const std::string stem = text::lower(resident.stem().string());
        std::error_code ec;
        for (const auto& entry : std::filesystem::directory_iterator(std::filesystem::absolute(resident).parent_path(), ec)) {
            if (text::lower(entry.path().filename().string()) == stem + ".ovl") {
                ovl = entry.path();
                break;
            }
        }
    }
    const Bytes res = fs::read_file(resident);
    const Bytes extra = ovl ? fs::read_file(*ovl) : Bytes();
    return open_boot_image(res, extra);
}

// ---- tables_end and standalone ---------------------------------------------------------------------------

std::uint64_t Module::tables_end() const {
    const Header& h = header_;
    const ByteView d = data_;
    const std::uint64_t o = ne_offset_;
    std::uint64_t end = std::max({o + 0x40, o + h.segment_table + 8 * std::uint64_t{h.segment_count},
                                  o + h.entry_table_offset + std::uint64_t{h.entry_table_length},
                                  o + h.module_ref_table + 2 * std::uint64_t{h.module_ref_count}});
    // the resident names, then (when there is one) the resource table and the names after its groups
    const eng::Tree names_tree = read_ne(d, o, base_, overlay_at_, "names");
    if (const eng::Node* names = names_tree.root.find("resident_names")) end = std::max(end, names->offset + names->size);
    if (h.resource_table != h.resident_names_table) {
        const eng::Tree res_tree = read_ne(d, o, base_, overlay_at_, "resources");
        if (const eng::Node* table = res_tree.root.find("resources"))
            end = std::max(end, table->offset + table->size);
    }
    const std::uint64_t imported = o + h.imported_names_table;  // imported names that are referred to
    std::vector<std::uint64_t> refs;
    if (const eng::Node* mod_refs = names_tree.root.find("module_refs"))
        for (const eng::Node& r : mod_refs->children) refs.push_back(r.u("offset"));
    for (const Segment& s : segments())
        for (const Relocation& r : relocations(s))
            if (const auto* by_name = std::get_if<ImportNameRef>(&r.target)) refs.push_back(by_name->name_offset);
    for (std::uint64_t off : refs)
        if (imported + off < d.size()) end = std::max(end, imported + off + 1 + d[imported + off]);
    return end;
}

namespace {

// The blob appended at the next multiple of 1 << shift; where it went, in those units (must fit 16 bits).
std::uint16_t place(io::ByteWriter& out, ByteView blob, unsigned shift) {
    if (shift > 31) throw FormatError(kReader, out.size(), "alignment shift is too large to lay the image out");
    out.align(std::size_t{1} << shift);
    const std::uint64_t at = out.size() >> shift;
    if (at > 0xFFFF) throw FormatError(kReader, out.size(), "standalone image is too large for 16-bit sector numbers");
    out.bytes(blob);
    return static_cast<std::uint16_t>(at);
}

}  // namespace

Bytes Module::standalone() const {
    const Header& h = header_;
    const ByteView d = data_;
    const std::uint64_t o = ne_offset_;
    const unsigned shift = h.alignment_shift;
    io::ByteWriter out;
    out.zeros(0x40);
    out.patch_u16(0, 0x5A4D);  // "MZ"
    out.patch_u16(0x18, 0x40);
    out.patch_u32(0x3C, 0x40);
    out.bytes(clamped(d, o, tables_end() - o));
    const auto segs = segments();
    for (std::size_t i = 0; i < segs.size(); ++i) {
        const Segment& s = segs[i];
        if (!s.file_offset) continue;
        std::uint64_t end = s.file_offset + s.length;
        if (auto count = (s.flags & kRelocInfo) ? try_get<std::uint16_t>(d, end) : std::nullopt) end += 2 + 8 * std::uint64_t{*count};
        const ByteView blob = clamped(d, s.file_offset, end - s.file_offset);
        out.patch_u16(0x40 + h.segment_table + 8 * i, place(out, blob, shift));
        // A boot image keeps, in a preloaded discardable segment's minimum allocation, the paragraph of its copy in the overlay (to load
        // it again after a discard), and in its length what the module's own minimum allocation was (the data padded with zeros to it):
        // such a segment of the standalone file is allocated its length. Any other keeps its own minimum allocation.
        if (overlay_at_ && (s.flags & (kPreload | kDiscardable)) == (kPreload | kDiscardable)) out.patch_u16(0x40 + h.segment_table + 8 * i + 6, u16(d, o + h.segment_table + 8 * i + 2));
    }
    if (overlay_at_) out.patch_u32(0x40 + 0x08, 0);   // (a boot image's CRC field links to the next module's header)
    if (h.resource_table != h.resident_names_table) {
        const auto res = resources();
        const eng::Tree tree = read_ne(d, o, base_, overlay_at_, "resources");
        const eng::Node& table = tree.root.get("resources");
        const unsigned rshift = static_cast<unsigned>(table.u("shift"));
        std::size_t next = 0;
        for (const eng::Node& type : table.get("types").children) {
            if (type.u("type_id") == 0) break;
            for (const eng::Node& item : type.get("items").children) {   // the record's first field is the resource's place
                if (next >= res.size()) throw FormatError(kReader, item.offset, "resource table is inconsistent");
                const Resource& r = res[next++];
                out.patch_u16(0x40 + (item.offset - o), place(out, clamped(d, r.file_offset, r.length), rshift));
            }
        }
    }
    const auto names = nonresident_names();
    io::ByteWriter table;
    for (const Name& n : names) {
        const Bytes raw = text::to_latin1(n.name);
        table.u8(static_cast<std::uint8_t>(raw.size()));
        table.bytes(raw);
        table.u16(n.ordinal);
    }
    table.u8(0);
    out.patch_u32(0x40 + 0x2C, names.empty() ? 0 : static_cast<std::uint32_t>(out.size()));
    out.patch_u16(0x40 + 0x20, names.empty() ? 0 : static_cast<std::uint16_t>(table.size()));
    if (!names.empty()) out.bytes(table.data());
    return out.take();
}

}  // namespace cb::formats::ne
