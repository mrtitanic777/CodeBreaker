// formats/uefi.cpp -- see uefi.hpp. The structures are those of the UEFI Platform Initialization Specification, volume 3.
#include "formats/uefi.hpp"

#include <algorithm>
#include <array>
#include <format>
#include <map>
#include <set>
#include <utility>

#include "core/error.hpp"
#include "core/fs.hpp"
#include "core/text.hpp"
#include "formats/deflate.hpp"
#include "formats/lzma.hpp"
#include "formats/read.hpp"
#include "formats/tiano.hpp"

namespace cb::formats::uefi {

namespace {

constexpr std::string_view kReader = "uefi";
constexpr std::size_t kGuid = 16;
constexpr std::size_t kVolumeHead = 56;           // without the block map
constexpr std::size_t kMarkAt = 40;               // "_FVH"
constexpr std::size_t kFileHead = 24, kLargeFileHead = 32;
constexpr unsigned kDeepest = 24;                 // sections in volumes in sections ...
constexpr std::uint64_t kMostUnpacked = std::uint64_t{1} << 30;   // of one image, all packed sections together

// File types.
constexpr std::uint8_t kRaw = 0x01, kDriver = 0x07, kPad = 0xF0;
// Section types.
constexpr std::uint8_t kCompression = 0x01, kGuided = 0x02, kPe32 = 0x10, kPic = 0x11, kTe = 0x12, kDxeDepends = 0x13, kVersion = 0x14, kUserName = 0x15,
                       kCompatibility16 = 0x16, kVolumeImage = 0x17, kFreeformGuid = 0x18, kRawData = 0x19, kPeiDepends = 0x1B, kMmDepends = 0x1C;

struct Named {
    std::string_view guid, name;
};
constexpr std::string_view kFfs2 = "8c8ce578-8a3d-4f1c-9935-896185c32dd3", kFfs3 = "5473c07a-3dcb-4dca-bd6f-1e9689e7349a";
constexpr Named kFileSystems[] = {
    {"7a9354d9-0468-444a-81ce-0bf617d890df", "FFS1"}, {kFfs2, "FFS2"}, {kFfs3, "FFS3"}, {"fff12b8d-7696-4c8b-a985-2747075b4f50", "variables"}};
constexpr Named kCapsules[] = {{"3b6686bd-0d76-4030-b70e-b5519e2fc5a0", "EFI capsule"},
                               {"6dcbd5ed-e82d-4c44-bda1-7194199ad92a", "firmware management capsule"},
                               {"4a3ca68b-7723-48fb-803d-578cc1fec44d", "AMI Aptio capsule, signed"},
                               {"14eebb90-890a-43db-aed1-5d3c4588a418", "AMI Aptio capsule"},
                               {"539182b9-abb5-4391-b69a-e3a943f72fcc", "Intel capsule"}};
constexpr std::string_view kGuidLzma = "ee4e5898-3914-4259-9d6e-dc7bd79403cf", kGuidLzmaX86 = "d42ae6bd-1352-4bfb-909a-ca72a6eae889",
                           kGuidTiano = "a31280ad-481e-41b6-95e8-127f4c984779", kGuidGzip = "1d301fe9-be79-4353-91c2-d23bc959ae0c",
                           kGuidZlibAmd = "ce3233f5-2cd6-4d87-9152-4a238bb6d1c4", kGuidBrotli = "3d532050-5cda-4fd0-879e-0f7f630d5afb",
                           kGuidCrc32 = "fc1bcdb0-7d31-49aa-936a-a4600d9dd083", kGuidSigned = "a7717414-c616-4977-9420-844712a735bf";
constexpr Named kMethods[] = {{kGuidLzma, "LZMA"}, {kGuidLzmaX86, "LZMA with the x86 filter"}, {kGuidTiano, "Tiano"}, {kGuidGzip, "gzip"},
                              {kGuidZlibAmd, "zlib (AMD)"}, {kGuidBrotli, "Brotli"}, {kGuidCrc32, "CRC-32"}, {kGuidSigned, "signed (RSA-2048, SHA-256)"}};
constexpr Named kFiles[] = {{"52c05b14-0b98-496c-bc3b-04b50211d680", "PeiCore"}, {"d6a2cb7f-6a18-4e2f-b43b-9920a733700a", "DxeCore"},
                            {"cef5b9a3-476d-497f-9fdc-e98143e0422c", "AmiVariables"}, {"1ba0062e-c779-4582-8566-336ae8f78f09", "ResetVector"}};
constexpr std::string_view kStoreSigned = "aaf32c78-947b-439a-a180-2e144ec37792", kStorePlain = "ddcf3616-3275-4164-98b6-fe85707ffe7d";

template <std::size_t N>
std::string_view name_in(const Named (&table)[N], std::string_view guid) {
    for (const Named& n : table)
        if (n.guid == guid) return n.name;
    return {};
}

std::string guid_at(ByteView d, std::uint64_t at) {
    const ByteView g = slice(d, at, kGuid, kReader);
    return std::format("{:08x}-{:04x}-{:04x}-{:02x}{:02x}-{:02x}{:02x}{:02x}{:02x}{:02x}{:02x}", le32(g, 0), le16(g, 4), le16(g, 6), g[8], g[9], g[10], g[11], g[12], g[13],
                       g[14], g[15]);
}

std::uint64_t align_up(std::uint64_t v, std::uint64_t a) { return (v + a - 1) / a * a; }

std::uint32_t u24(ByteView d, std::uint64_t at) {
    const ByteView b = slice(d, at, 3, kReader);
    return b[0] | b[1] << 8 | static_cast<std::uint32_t>(b[2]) << 16;
}

bool all_are(ByteView d, std::uint8_t value) {
    return std::all_of(d.begin(), d.end(), [value](std::uint8_t b) { return b == value; });
}
bool is_blank(ByteView d) { return d.empty() || ((d[0] == 0 || d[0] == 0xFF) && all_are(d, d[0])); }

Bytes copy(ByteView d) { return Bytes(d.begin(), d.end()); }

// The UTF-16 text at the start of some bytes, up to its zero.
std::string wide_text(ByteView d) {
    std::u16string s;
    for (std::size_t at = 0; at + 1 < d.size(); at += 2) {
        const char16_t c = le16(d, at);
        if (c == 0) break;
        s += c;
    }
    std::string out;
    for (std::size_t k = 0; k < s.size(); ++k) {
        std::uint32_t c = s[k];
        if (c >= 0xD800 && c < 0xDC00 && k + 1 < s.size() && s[k + 1] >= 0xDC00 && s[k + 1] < 0xE000) c = 0x10000 + ((c - 0xD800) << 10) + (s[++k] - 0xDC00u);
        else if (c >= 0xD800 && c < 0xE000) c = 0xFFFD;
        if (c < 0x80) {
            out += static_cast<char>(c);
        } else if (c < 0x800) {
            out += static_cast<char>(0xC0 | c >> 6);
            out += static_cast<char>(0x80 | (c & 63));
        } else if (c < 0x10000) {
            out += static_cast<char>(0xE0 | c >> 12);
            out += static_cast<char>(0x80 | (c >> 6 & 63));
            out += static_cast<char>(0x80 | (c & 63));
        } else {
            out += static_cast<char>(0xF0 | c >> 18);
            out += static_cast<char>(0x80 | (c >> 12 & 63));
            out += static_cast<char>(0x80 | (c >> 6 & 63));
            out += static_cast<char>(0x80 | (c & 63));
        }
    }
    return out;
}

// A volume's header at `at`: its mark, a revision there is, and words that add up to 0.
bool is_volume(ByteView d, std::uint64_t at) {
    if (at > d.size() || d.size() - at < kVolumeHead || !starts_with(d, at + kMarkAt, "_FVH")) return false;
    const ByteView v = d.subspan(at);
    const std::uint64_t length = le64(v, 32);
    const std::uint16_t head = le16(v, 48);
    if (v[55] != 1 && v[55] != 2) return false;
    if (head < kVolumeHead || head % 2 != 0 || head > v.size() || length < head) return false;
    std::uint16_t sum = 0;
    for (std::size_t k = 0; k < head; k += 2) sum = static_cast<std::uint16_t>(sum + le16(v, k));
    return sum == 0;
}

bool file_head_is_right(ByteView f, std::size_t head) {
    std::uint8_t sum = 0;
    for (std::size_t k = 0; k < head; ++k) sum = static_cast<std::uint8_t>(sum + f[k]);
    return static_cast<std::uint8_t>(sum - f[17] - f[23]) == 0;   // (the data's checksum and the state are left out)
}

// The name a program's debug data has for it ("c:\build\Setup.pdb": "Setup"); empty when there is none.
std::string debug_name(ByteView program) {
    for (const auto& [mark, skip] : {std::pair{"RSDS", 24}, std::pair{"NB10", 16}}) {
        for (auto at = formats::find(program, std::string_view(mark)); at; at = formats::find(program, std::string_view(mark), *at + 4)) {
            std::string path = cstring(program, *at + static_cast<std::uint64_t>(skip), 260);
            const std::string lower = text::lower(path);
            if (!lower.ends_with(".pdb") && !lower.ends_with(".dll") && !lower.ends_with(".debug")) continue;
            path.resize(path.rfind('.'));
            if (const std::size_t cut = path.find_last_of("/\\"); cut != std::string::npos) path.erase(0, cut + 1);
            if (!path.empty() && std::all_of(path.begin(), path.end(), [](char c) { return c >= ' ' && c < 127; })) return path;
        }
    }
    return {};
}

std::uint16_t pe_machine(ByteView pe) {
    const std::uint64_t at = try_get<std::uint32_t>(pe, 0x3C).value_or(0);
    return starts_with(pe, 0, "MZ") && starts_with(pe, at, std::string_view("PE\0\0", 4)) ? try_get<std::uint16_t>(pe, at + 4).value_or(0) : std::uint16_t{0};
}

std::string_view section_name(std::uint8_t type) {
    switch (type) {
        case kCompression: return "compressed section";
        case kGuided: return "section packed or checked by its GUID";
        case kPe32: return "program (PE)";
        case kPic: return "position-independent code";
        case kTe: return "program (TE)";
        case kDxeDepends: return "dependency (DXE)";
        case kVersion: return "version";
        case kUserName: return "name";
        case kCompatibility16: return "16-bit code";
        case kVolumeImage: return "volume image";
        case kFreeformGuid: return "data with a GUID";
        case kRawData: return "data";
        case kPeiDepends: return "dependency (PEI)";
        case kMmDepends: return "dependency (SMM)";
        default: return {};
    }
}

// ---- variables ---------------------------------------------------------------------------------------------------------------------

// AMI's store: records "NVAR", size, the offset of the newer value, attributes, whose it is, a name, the data. GUIDs are numbered from the
// store's end. Returns how many bytes of it the records take.
namespace nvar {
constexpr std::uint8_t kAsciiName = 0x02, kGuidHere = 0x04, kDataOnly = 0x08, kExtended = 0x10, kValid = 0x80;
constexpr std::size_t kHead = 10;
constexpr std::uint32_t kNone = 0xFFFFFF;

struct Record {
    std::uint8_t attributes = 0;
    std::uint32_t next = kNone;
    ByteView body;   // behind the head, without the extended header at its end
};
std::optional<Record> record_at(ByteView store, std::uint64_t at) {
    if (!starts_with(store, at, "NVAR") || store.size() - at < kHead) return std::nullopt;
    const std::uint16_t size = le16(store, at + 4);
    if (size < kHead || size > store.size() - at) return std::nullopt;
    Record r{store[at + 9], u24(store, at + 6), store.subspan(at + kHead, size - kHead)};
    if ((r.attributes & kExtended) != 0 && r.body.size() >= 2) {
        const std::uint16_t extra = le16(r.body, r.body.size() - 2);
        if (extra <= r.body.size()) r.body = r.body.first(r.body.size() - extra);
    }
    return r;
}

std::uint64_t read(ByteView store, ByteView guids, const std::string& prefix, std::uint64_t offset, bool unpacked, std::vector<Variable>& out, unsigned depth) {
    std::uint64_t at = 0;
    while (const auto r = record_at(store, at)) {
        const std::uint64_t here = at;
        at += le16(store, at + 4);
        if ((r->attributes & kDataOnly) != 0) continue;   // (a newer value of a variable before it)
        Variable v;
        v.store = offset;
        v.store_unpacked = unpacked;
        v.attributes = r->attributes;
        v.current = (r->attributes & kValid) != 0;
        ByteView body = r->body;
        if ((r->attributes & kGuidHere) != 0) {
            if (body.size() < kGuid) continue;
            v.guid = guid_at(body, 0);
            body = body.subspan(kGuid);
        } else {
            if (body.empty()) continue;
            const std::uint64_t back = (body[0] + std::uint64_t{1}) * kGuid;
            if (back <= guids.size() && !all_are(guids.subspan(guids.size() - back, kGuid), 0xFF)) v.guid = guid_at(guids, guids.size() - back);   // (a chip may have the table blank)
            body = body.subspan(1);
        }
        std::size_t taken = 0;
        if ((r->attributes & kAsciiName) != 0) {
            v.name = cstring(body, 0);
            taken = find_byte(body, 0).value_or(body.size());
            taken = std::min(taken + 1, body.size());
        } else {
            v.name = wide_text(body);
            while (taken + 1 < body.size() && le16(body, taken) != 0) taken += 2;
            taken = std::min(taken + 2, body.size());
        }
        v.name = prefix + v.name;
        ByteView value = body.subspan(taken);
        // the newest value, by the chain of records (each link leads forward, so it ends)
        std::uint64_t link = here;
        for (std::optional<Record> newer = r; newer && newer->next != kNone && newer->next != 0;) {
            link += newer->next;
            newer = record_at(store, link);
            if (newer && (newer->attributes & kDataOnly) != 0) value = newer->body;
        }
        if (depth < 2 && starts_with(value, 0, "NVAR")) {   // (the default values of a whole set of variables, as a store in a variable)
            read(value, guids, v.name + "/", offset, unpacked, out, depth + 1);
            continue;
        }
        v.data = copy(value);
        out.push_back(std::move(v));
    }
    return at;
}
}  // namespace nvar

// EDK2's store: a GUID, the store's size, two bytes that say it is in use, then records that begin with 55AAh.
bool read_edk_store(ByteView d, std::uint64_t offset, bool unpacked, std::vector<Variable>& out) {
    constexpr std::size_t kHead = 28;
    if (d.size() < kHead) return false;
    const std::string kind = guid_at(d, 0);
    if (kind != kStoreSigned && kind != kStorePlain) return false;
    const bool with_time = kind == kStoreSigned;
    const std::size_t head = with_time ? 60 : 32, sizes = with_time ? 36 : 8;
    const ByteView store = clamped(d, 0, le32(d, kGuid));
    for (std::uint64_t at = kHead; at + head <= store.size() && le16(store, at) == 0x55AA;) {
        const std::uint32_t name_size = le32(store, at + sizes), data_size = le32(store, at + sizes + 4);
        const std::uint64_t room = store.size() - at - head;
        if (name_size > room || data_size > room - name_size) break;
        Variable v;
        v.store = offset;
        v.store_unpacked = unpacked;
        v.attributes = le32(store, at + 4);
        v.current = (store[at + 2] & 0xFE) == 0x3E;   // written in full, and not deleted (3Fh; 3Eh while a newer one is written)
        v.guid = guid_at(store, at + sizes + 8);
        v.name = wide_text(store.subspan(at + head, name_size));
        v.data = copy(store.subspan(at + head + name_size, data_size));
        out.push_back(std::move(v));
        at = align_up(at + head + name_size + data_size, 4);
    }
    return true;
}

// ---- volumes, files, sections ------------------------------------------------------------------------------------------------------

// What the sections of one file say of it.
struct FileFacts {
    std::string name, version, depends;
    std::vector<Program> programs;
};

class Reader {
public:
    explicit Reader(Image& image) : image_(image) {}

    // The volume that begins `d`, which lies at `offset`.
    Node volume(ByteView d, std::uint64_t offset, bool unpacked, unsigned depth);
    Node region(std::string name, ByteView d, std::uint64_t offset) {
        Node n = part(Kind::Region, std::move(name), offset, d.size(), false);
        n.data = copy(d);
        return n;
    }
    Node padding(std::string name, ByteView d, std::uint64_t offset, bool unpacked) {
        Node n = part(Kind::Padding, std::move(name), offset, d.size(), unpacked);
        if (is_blank(d)) n.detail = "blank";
        else n.data = copy(d);
        return n;
    }

private:
    static Node part(Kind kind, std::string name, std::uint64_t offset, std::uint64_t size, bool unpacked) {
        Node n;
        n.kind = kind;
        n.name = std::move(name);
        n.offset = offset;
        n.size = size;
        n.unpacked = unpacked;
        return n;
    }
    void problem(Node& n, std::string what) {
        n.problems.push_back(std::move(what));
        ++image_.problems;
    }
    void files(Node& volume, ByteView v, std::uint64_t at, std::uint64_t offset, bool unpacked, unsigned depth);
    Node file(ByteView f, std::size_t head, std::uint64_t offset, bool unpacked, unsigned depth, std::uint8_t volume_revision);
    // The chain of sections in `d` as children of `parent`.
    void sections(Node& parent, ByteView d, std::uint64_t offset, bool unpacked, unsigned depth, FileFacts& facts);
    void packed_section(Node& n, ByteView section, std::size_t head, std::uint64_t offset, bool unpacked, unsigned depth, FileFacts& facts);
    void unpacked_sections(Node& n, Bytes data, unsigned depth, FileFacts& facts);
    void program(Node& n, ByteView body, FileFacts& facts);
    // Data that may be a store of variables or a volume again; otherwise kept as it is.
    void plain_data(Node& n, ByteView d, std::uint64_t offset, bool unpacked, unsigned depth);

    Image& image_;
    std::uint64_t total_ = 0;   // unpacked so far
};

Node Reader::volume(ByteView d, std::uint64_t offset, bool unpacked, unsigned depth) {
    const std::uint64_t length = le64(d, 32);
    const ByteView v = clamped(d, 0, length);
    Node n = part(Kind::Volume, {}, offset, v.size(), unpacked);
    ++image_.volumes;
    n.guid = guid_at(v, kGuid);
    const std::string_view system = name_in(kFileSystems, n.guid);
    n.name = std::format("volume ({})", system.empty() ? std::string_view("unknown file system") : system);
    if (v.size() < length) problem(n, std::format("cut short: {} bytes of {}", v.size(), length));
    const std::uint16_t head = le16(v, 48), extended = le16(v, 52);
    std::uint64_t at = head;
    if (v[55] == 2 && extended != 0) {
        if (extended <= v.size() && v.size() - extended >= kGuid + 4) {
            n.detail = "named " + guid_at(v, extended);
            at = std::max<std::uint64_t>(at, extended + std::uint64_t{le32(v, extended + kGuid)});
        } else {
            problem(n, "its extended header lies outside it");
        }
    }
    at = align_up(at, 8);
    if (depth >= kDeepest) {
        problem(n, "too many levels");
        n.data = copy(v);
        return n;
    }
    const bool has_files = (!system.empty() && system != "variables") ||
                           (system.empty() && at + kFileHead <= v.size() && !is_blank(v.subspan(at, kFileHead)) && file_head_is_right(v.subspan(at), kFileHead));
    if (has_files) files(n, v, at, offset, unpacked, depth);
    else if (at < v.size()) plain_data(n, v.subspan(at), offset + at, unpacked, depth + 1);
    return n;
}

void Reader::files(Node& volume, ByteView v, std::uint64_t at, std::uint64_t offset, bool unpacked, unsigned depth) {
    const std::uint8_t erased = (le32(v, 44) & 0x800) != 0 ? 0xFF : 0;
    while (at < v.size()) {
        const ByteView rest = v.subspan(at);
        if (rest.size() < kFileHead || all_are(rest.first(kFileHead), erased)) {
            if (all_are(rest, erased)) {
                if (rest.size() >= kFileHead) volume.children.push_back(padding("free room", rest, offset + at, unpacked));
            } else {
                volume.children.push_back(padding("behind the last file", rest, offset + at, unpacked));
            }
            return;
        }
        const bool large = (rest[19] & 1) != 0 && volume.guid == kFfs3 && rest.size() >= kLargeFileHead;
        const std::size_t head = large ? kLargeFileHead : kFileHead;
        const std::uint64_t size = large ? le64(rest, kFileHead) : u24(rest, 20);
        const bool right = file_head_is_right(rest, head);
        if (size < head || size > rest.size() || !right) {
            problem(volume, std::format("a damaged file header at {:X}h: the files behind it are not read", offset + at));
            volume.children.push_back(padding("unread", rest, offset + at, unpacked));
            return;
        }
        Node n = file(rest.first(static_cast<std::size_t>(size)), head, offset + at, unpacked, depth, v[55]);
        const std::uint8_t state = erased == 0xFF ? static_cast<std::uint8_t>(~rest[23]) : rest[23];
        if ((state & 0x10) != 0) n.detail += n.detail.empty() ? "deleted" : ", deleted";
        volume.children.push_back(std::move(n));
        at = align_up(at + size, 8);
    }
}

Node Reader::file(ByteView f, std::size_t head, std::uint64_t offset, bool unpacked, unsigned depth, std::uint8_t volume_revision) {
    const std::uint8_t type = f[18];
    const ByteView body = f.subspan(head);
    if (type == kPad) return padding("padding file", body, offset + head, unpacked);
    Node n = part(Kind::File, {}, offset, f.size(), unpacked);
    ++image_.files;
    n.type = type;
    n.guid = guid_at(f, 0);
    // the data's checksum, or the fixed value of a file without one
    if ((f[19] & 0x40) != 0) {
        std::uint8_t sum = f[17];
        for (const std::uint8_t b : body) sum = static_cast<std::uint8_t>(sum + b);
        if (sum != 0) problem(n, "its checksum is wrong");
    } else if (f[17] != (volume_revision == 1 ? 0x5A : 0xAA)) {
        problem(n, "no checksum, and not the value that says so");
    }
    FileFacts facts;
    if (type == kRaw) plain_data(n, body, offset + head, unpacked, depth + 1);
    else sections(n, body, offset + head, unpacked, depth + 1, facts);
    if (facts.name.empty())
        for (const Program& p : facts.programs)
            if (facts.name.empty()) facts.name = debug_name(p.data);
    if (facts.name.empty()) facts.name = name_in(kFiles, n.guid);
    n.name = file_type_name(type) + (facts.name.empty() ? std::string() : " " + facts.name);
    for (const std::string& more : {facts.version.empty() ? std::string() : "version " + facts.version, facts.depends.empty() ? std::string() : "needs " + facts.depends})
        if (!more.empty()) n.detail += (n.detail.empty() ? "" : ", ") + more;
    for (Program& p : facts.programs) {
        p.name = facts.name.empty() ? n.guid : facts.name;
        p.guid = n.guid;
        p.file_type = type;
        p.depends = facts.depends;
        p.version = facts.version;
        image_.programs.push_back(std::move(p));
    }
    return n;
}

void Reader::sections(Node& parent, ByteView d, std::uint64_t offset, bool unpacked, unsigned depth, FileFacts& facts) {
    if (depth >= kDeepest) {
        problem(parent, "too many levels");
        parent.children.push_back(padding("unread", d, offset, unpacked));
        return;
    }
    for (std::uint64_t at = 0; at + 4 <= d.size();) {
        std::size_t head = 4;
        std::uint64_t size = u24(d, at);
        const std::uint8_t type = d[at + 3];
        if (size == 0xFFFFFF && d.size() - at >= 8) {
            size = le32(d, at + 4);
            head = 8;
        }
        if (size < head || size > d.size() - at) {
            const ByteView rest = d.subspan(at);
            if (is_blank(rest)) return;   // (room behind the last section)
            if (at == 0 && section_name(type).empty()) {
                parent.data = copy(d);   // (a vendor's file whose contents are no sections)
                return;
            }
            problem(parent, std::format("a damaged section at {:X}h", offset + at));
            parent.children.push_back(padding("unread", rest, offset + at, unpacked));
            return;
        }
        const ByteView section = d.subspan(at, size), body = section.subspan(head);
        Node n = part(Kind::Section, {}, offset + at, size, unpacked);
        n.type = type;
        n.name = section_name(type);
        if (n.name.empty()) n.name = std::format("section type {:02X}h", type);
        switch (type) {
            case kCompression:
            case kGuided: packed_section(n, section, head, offset + at, unpacked, depth, facts); break;
            case kPe32:
            case kTe: program(n, body, facts); break;
            case kDxeDepends:
            case kPeiDepends:
            case kMmDepends:
                if (std::optional<std::string> what = dependency_text(body)) {
                    n.detail = *what;
                    if (!facts.depends.empty() && facts.depends != *what) facts.depends += "; " + *what;   // (one for DXE, one for SMM)
                    else facts.depends = std::move(*what);
                } else {
                    problem(n, "a damaged dependency expression");
                    n.data = copy(body);
                }
                break;
            case kVersion:
                n.detail = body.size() > 2 ? wide_text(body.subspan(2)) : std::string();
                if (body.size() >= 2) n.detail += std::format("{}(build {})", n.detail.empty() ? "" : " ", le16(body, 0));
                facts.version = n.detail;
                break;
            case kUserName: facts.name = n.detail = wide_text(body); break;
            case kVolumeImage: {
                // (the volume may lie behind some bytes of alignment)
                std::uint64_t from = 0;
                while (from + kVolumeHead <= body.size() && from < 16 && !is_volume(body, from)) from += 4;
                if (is_volume(body, from)) {
                    n.children.push_back(volume(body.subspan(from), offset + at + head + from, unpacked, depth + 1));
                } else {
                    problem(n, "no volume in it");
                    n.data = copy(body);
                }
                break;
            }
            case kFreeformGuid:
                if (body.size() >= kGuid) {
                    n.guid = guid_at(body, 0);
                    n.data = copy(body.subspan(kGuid));
                } else {
                    problem(n, "too short");
                    n.data = copy(body);
                }
                break;
            case kRawData: plain_data(n, body, offset + at + head, unpacked, depth + 1); break;
            default: n.data = copy(body); break;
        }
        parent.children.push_back(std::move(n));
        at = align_up(at + size, 4);
    }
}

void Reader::packed_section(Node& n, ByteView section, std::size_t head, std::uint64_t offset, bool unpacked, unsigned depth, FileFacts& facts) {
    const ByteView body = section.subspan(head);
    try {
        if (n.type == kCompression) {
            const std::uint32_t size = get<std::uint32_t>(body, 0, kReader);
            const std::uint8_t method = get<std::uint8_t>(body, 4, kReader);
            const ByteView data = body.subspan(5);
            if (method == 0) {
                n.detail = "not compressed";
                sections(n, data, offset + head + 5, unpacked, depth + 1, facts);
                return;
            }
            if (method != 1 && method != 2) throw FormatError(kReader, offset, std::format("compression type {} is not known", method));
            claimed_size(size, data.size(), 0, kReader, offset);
            Bytes out;
            if (method == 1) {
                n.detail = "EFI compression";
                out = tiano::decompress(data);
            } else {
                n.detail = "LZMA";
                out = lzma::decompress_with_header(data);
            }
            if (out.size() != size) throw FormatError(kReader, offset, std::format("{} bytes unpacked, the header says {}", out.size(), size));
            unpacked_sections(n, std::move(out), depth, facts);
            return;
        }
        n.guid = guid_at(body, 0);
        const std::string_view method = name_in(kMethods, n.guid);
        n.detail = method;
        const std::uint16_t data_at = get<std::uint16_t>(body, kGuid, kReader), attributes = get<std::uint16_t>(body, kGuid + 2, kReader);
        if (data_at < head + kGuid + 4 || data_at > section.size()) throw FormatError(kReader, offset, "its data lies outside it");
        const ByteView data = section.subspan(data_at);
        if (n.guid == kGuidLzma || n.guid == kGuidLzmaX86) {
            Bytes out = lzma::decompress_with_header(data);
            if (n.guid == kGuidLzmaX86) lzma::unfilter_x86(out);
            unpacked_sections(n, std::move(out), depth, facts);
        } else if (n.guid == kGuidTiano) {
            unpacked_sections(n, tiano::decompress(data, tiano::Variant::Tiano), depth, facts);
        } else if (n.guid == kGuidGzip || n.guid == kGuidZlibAmd) {
            constexpr std::size_t kAmdHead = 0x100;   // (the security processor's header: the packed size at 14h)
            ByteView packed = data;
            if (n.guid == kGuidZlibAmd) packed = slice(data, kAmdHead, get<std::uint32_t>(data, 0x14, kReader), kReader);
            deflate::Inflated out = deflate::inflate_all(packed, n.guid == kGuidGzip ? deflate::Wrap::gzip : deflate::Wrap::zlib);
            if (out.status != deflate::Status::end) throw FormatError(kReader, offset, "its packed data is damaged");
            unpacked_sections(n, std::move(out.data), depth, facts);
        } else if (n.guid == kGuidCrc32 || n.guid == kGuidSigned || (attributes & 1) == 0) {   // (readable as it is)
            if (method.empty()) n.detail = "readable as it is";
            sections(n, data, offset + data_at, unpacked, depth + 1, facts);
        } else {
            throw UnsupportedError(kReader, offset, method.empty() ? std::string("packed by a method that is not known") : std::format("packed with {}, which is not read", method));
        }
    } catch (const FormatError& e) {
        problem(n, e.what());
        n.children.clear();
        n.data = copy(body);
    }
}

void Reader::unpacked_sections(Node& n, Bytes data, unsigned depth, FileFacts& facts) {
    total_ += data.size();
    if (total_ > kMostUnpacked) throw FormatError(kReader, n.offset, "the image unpacks to more than any real one holds");
    sections(n, data, 0, true, depth + 1, facts);
}

void Reader::program(Node& n, ByteView body, FileFacts& facts) {
    Program p;
    if (n.type == kTe) {
        try {
            p.data = pe_of_te(body);
            p.from_te = true;
        } catch (const FormatError& e) {
            problem(n, e.what());
            n.data = copy(body);
            return;
        }
    } else {
        p.data = copy(body);
    }
    p.machine = pe_machine(p.data);
    if (p.machine == 0) {
        problem(n, "no PE file");
        n.data = copy(body);
        return;
    }
    facts.programs.push_back(std::move(p));
}

void Reader::plain_data(Node& n, ByteView d, std::uint64_t offset, bool unpacked, unsigned depth) {
    const std::size_t before = image_.variables.size();
    if (starts_with(d, 0, "NVAR")) nvar::read(d, d, {}, offset, unpacked, image_.variables, 0);
    else if (!read_edk_store(d, offset, unpacked, image_.variables) && depth < kDeepest && is_volume(d, 0)) {
        n.children.push_back(volume(d, offset, unpacked, depth + 1));
        const std::uint64_t size = n.children.back().size;
        if (size < d.size()) n.children.push_back(padding("behind the volume", d.subspan(size), offset + size, unpacked));
        return;
    }
    if (image_.variables.size() != before) {
        Node store = part(Kind::Variables, std::format("{} variables", image_.variables.size() - before), offset, d.size(), unpacked);
        store.data = copy(d);
        n.children.push_back(std::move(store));
        return;
    }
    try {
        for (OptionProgram& option : option_rom_programs(d)) {
            Program p;
            p.name = std::format("option-rom-{:04x}-{:04x}", option.vendor, option.device);
            p.file_type = kDriver;
            p.machine = pe_machine(option.data);
            p.data = std::move(option.data);
            image_.programs.push_back(std::move(p));
        }
    } catch (const FormatError& e) {
        problem(n, e.what());
    }
    if (is_blank(d)) n.detail += n.detail.empty() ? "blank" : ", blank";
    else n.data = copy(d);
}

// ---- around the volumes -----------------------------------------------------------------------------------------------------------

struct Span {
    std::uint64_t from = 0, to = 0;
    std::string name;
};

// The regions of Intel's flash descriptor except the BIOS's own, in the chip's order.
std::vector<Span> intel_regions(ByteView d, std::uint64_t base) {
    constexpr std::string_view kNames[] = {"flash descriptor", "BIOS", "management engine", "gigabit Ethernet", "platform data", "", "", "", "embedded controller"};
    std::vector<Span> out;
    if (try_get<std::uint32_t>(d, base + 0x10).value_or(0) != 0x0FF0A55A) return out;
    const std::uint64_t table = base + ((get<std::uint32_t>(d, base + 0x14, kReader) >> 16 & 0xFF) << 4);
    for (std::size_t k = 0; k < std::size(kNames); ++k) {
        const std::uint32_t r = try_get<std::uint32_t>(d, table + 4 * k).value_or(0x7FFF);
        const std::uint64_t from = base + (std::uint64_t{r & 0x7FFF} << 12), to = base + ((std::uint64_t{r >> 16 & 0x7FFF} + 1) << 12);
        if (k == 1 || kNames[k].empty() || from >= to || to > d.size()) continue;
        if (k != 0 && from == base) continue;   // (an unused region: 0 to 0)
        out.push_back({from, to, "region: " + std::string(kNames[k])});
    }
    std::sort(out.begin(), out.end(), [](const Span& a, const Span& b) { return a.from < b.from; });
    std::vector<Span> apart;
    for (Span& s : out)
        if (apart.empty() || s.from >= apart.back().to) apart.push_back(std::move(s));
    return apart;
}

// The bytes between two parts: volumes, and what is none.
void read_span(ByteView file, std::uint64_t from, std::uint64_t to, Reader& reader, Image& image) {
    const ByteView d = file.first(static_cast<std::size_t>(to));
    while (from < to) {
        const std::uint64_t at = find(d, from).value_or(to);
        if (at > from) image.nodes.push_back(reader.padding("between the volumes", d.subspan(from, at - from), from, false));
        if (at >= to) return;
        image.nodes.push_back(reader.volume(d.subspan(at), at, false, 0));
        from = at + image.nodes.back().size;
    }
}

}  // namespace

std::optional<std::uint64_t> find(ByteView file, std::uint64_t from) {
    const std::string_view text = as_text(file);
    for (std::size_t at = text.find("_FVH", from); at != std::string_view::npos; at = text.find("_FVH", at + 1))
        if (at >= from + kMarkAt && is_volume(file, at - kMarkAt)) return at - kMarkAt;
    return std::nullopt;
}

Image read(ByteView file) {
    if (!find(file)) throw FormatError(kReader, 0, "no firmware volume in the file");
    Image image;
    image.size = file.size();
    Reader reader(image);
    std::uint64_t at = 0;
    if (file.size() >= 28) {
        const std::string guid = guid_at(file, 0);
        const std::uint32_t head = le32(file, kGuid);
        if (const std::string_view name = name_in(kCapsules, guid); !name.empty() && head >= 28 && head <= file.size()) {
            Node n;
            n.kind = Kind::Capsule;
            n.guid = guid;
            n.name = "header: " + std::string(name);
            n.size = head;
            n.data = copy(file.first(head));
            image.nodes.push_back(std::move(n));
            at = head;
        }
    }
    for (const Span& s : intel_regions(file, at)) {
        read_span(file, at, s.from, reader, image);
        image.nodes.push_back(reader.region(s.name, file.subspan(s.from, s.to - s.from), s.from));
        at = s.to;
    }
    read_span(file, at, file.size(), reader, image);
    image.psp = amd_psp::directories(file);
    for (const amd_psp::Directory& d : image.psp)
        for (const amd_psp::Entry& e : d.entries) image.problems += e.problem.empty() ? 0 : 1;
    return image;
}

std::string file_type_name(std::uint8_t type) {
    static constexpr std::string_view kNames[] = {"",       "raw file",       "data file",       "start code (SEC)",     "PEI core",   "DXE core",  "PEI module",          "driver",
                                                  "PEI module and driver", "application", "SMM driver", "volume file", "SMM and DXE driver", "SMM core", "standalone MM driver", "standalone MM core"};
    if (type != 0 && type < std::size(kNames)) return std::string(kNames[type]);
    return type == kPad ? "padding file" : std::format("file type {:02X}h", type);
}

std::optional<std::string> dependency_text(ByteView expression) {
    struct Term {
        std::string text;
        std::uint8_t op = 0;   // the operator it is made with, 0 for a single term
    };
    std::vector<Term> stack;
    const auto inside = [](const Term& t, std::uint8_t op) { return t.op == 0 || t.op == op ? t.text : "(" + t.text + ")"; };
    for (std::size_t at = 0; at < expression.size();) {
        const std::uint8_t op = expression[at++];
        switch (op) {
            case 0x00:
            case 0x01:   // before or after another driver: the whole expression
                if (expression.size() - at < kGuid) return std::nullopt;
                return (op == 0 ? "to run before " : "to run after ") + guid_at(expression, at);
            case 0x02:
                if (expression.size() - at < kGuid) return std::nullopt;
                stack.push_back({guid_at(expression, at)});
                at += kGuid;
                break;
            case 0x03:
            case 0x04: {
                if (stack.size() < 2) return std::nullopt;
                const Term right = std::move(stack.back());
                stack.pop_back();
                stack.back() = {inside(stack.back(), op) + (op == 3 ? " and " : " or ") + inside(right, op), op};
                break;
            }
            case 0x05:
                if (stack.empty()) return std::nullopt;
                stack.back() = {"not " + inside(stack.back(), 0), 0};
                break;
            case 0x06: stack.push_back({"true"}); break;
            case 0x07: stack.push_back({"false"}); break;
            case 0x08: return stack.size() == 1 ? std::optional(stack.back().text) : std::nullopt;
            case 0x09: break;   // (only once it is asked for)
            default: return std::nullopt;
        }
    }
    return std::nullopt;   // (no end)
}

std::vector<OptionProgram> option_rom_programs(ByteView rom) {
    constexpr std::uint8_t kUefiCode = 3, kLast = 0x80;
    std::vector<OptionProgram> out;
    for (std::uint64_t at = 0; starts_with(rom, at, "\x55\xAA") && rom.size() - at >= 0x1A;) {
        const ByteView image = rom.subspan(at);
        const std::uint16_t about = le16(image, 0x18);
        if (!starts_with(image, about, "PCIR") || image.size() - about < 0x18) break;
        const std::uint64_t size = std::uint64_t{le16(image, about + 0x10u)} * 512;
        if (size == 0) break;
        if (image[about + 0x14u] == kUefiCode && le32(image, 4) == 0x0EF1) {
            const ByteView program = slice(image, le16(image, 0x16), std::min<std::uint64_t>(std::uint64_t{le16(image, 2)} * 512, image.size()) - std::min<std::uint64_t>(le16(image, 0x16), image.size()), kReader);
            OptionProgram p{le16(image, about + 4u), le16(image, about + 6u), le16(image, 0x0C) == 1 ? tiano::decompress(program) : copy(program)};
            if (pe_machine(p.data) == 0) throw FormatError(kReader, at, "an option ROM whose program is no PE file");
            out.push_back(std::move(p));
        }
        if ((image[about + 0x15u] & kLast) != 0) break;
        at += size;
    }
    return out;
}

Bytes pe_of_te(ByteView te) {
    constexpr std::size_t kTeHead = 40, kDosHead = 0x40, kSectionHead = 40;
    if (te.size() < kTeHead) throw TruncatedError(kReader, 0, kTeHead, te.size());
    if (!starts_with(te, 0, "VZ")) throw FormatError(kReader, 0, "no TE header");
    const std::uint16_t machine = le16(te, 2), stripped = le16(te, 6);
    const std::uint8_t sections = te[4];
    const bool wide = machine == 0x8664 || machine == 0xAA64 || machine == 0x0200 || machine == 0x5064 || machine == 0x6264;
    const std::size_t optional_size = wide ? 0xF0 : 0xE0, nt_size = 24 + optional_size;
    if (stripped < nt_size + kDosHead) throw FormatError(kReader, 6, std::format("{} bytes left out are fewer than a PE file's headers", stripped));
    if (te.size() - kTeHead < sections * kSectionHead) throw TruncatedError(kReader, kTeHead, sections * kSectionHead, te.size() - kTeHead);
    Bytes out(stripped, 0);
    append(out, te.subspan(kTeHead));
    const auto put = [&out](std::size_t at, std::uint64_t v, unsigned bytes) {
        for (unsigned k = 0; k < bytes; ++k) out.at(at + k) = static_cast<std::uint8_t>(v >> (8 * k));
    };
    // what the sections say of the sizes that are left out
    std::uint32_t code = 0, data = 0, end = 0, first_raw = static_cast<std::uint32_t>(out.size()), section_align = 0, file_align = 0;
    for (std::size_t k = 0; k < sections; ++k) {
        const std::size_t s = stripped + k * kSectionHead;
        const std::uint32_t size = le32(out, s + 8), address = le32(out, s + 12), raw = le32(out, s + 16), raw_at = le32(out, s + 20), flags = le32(out, s + 36);
        (flags & 0x20 ? code : data) += raw;
        end = std::max(end, address + std::max(size, raw));
        section_align |= address;
        if (raw != 0) {
            first_raw = std::min(first_raw, raw_at);
            file_align |= raw_at;
        }
    }
    const auto lowest_bit = [](std::uint32_t v, std::uint32_t most) { return v == 0 ? most : std::min(v & (~v + 1), most); };
    section_align = std::max<std::uint32_t>(lowest_bit(section_align, 0x1000), 0x20);
    file_align = std::min(std::max<std::uint32_t>(lowest_bit(file_align, 0x200), 0x20), section_align);
    const std::size_t pe = stripped - nt_size, opt = pe + 24;
    out[0] = 'M';
    out[1] = 'Z';
    put(0x3C, pe, 4);
    out[pe] = 'P';
    out[pe + 1] = 'E';
    put(pe + 4, machine, 2);
    put(pe + 6, sections, 2);
    put(pe + 20, optional_size, 2);
    put(pe + 22, wide ? 0x22 : 0x102, 2);
    put(opt, wide ? 0x20B : 0x10B, 2);
    put(opt + 4, code, 4);
    put(opt + 8, data, 4);
    put(opt + 16, le32(te, 8), 4);
    put(opt + 20, le32(te, 12), 4);
    if (wide) put(opt + 24, le64(te, 16), 8);
    else put(opt + 28, le64(te, 16), 4);
    put(opt + 32, section_align, 4);
    put(opt + 36, file_align, 4);
    put(opt + 56, align_up(end, section_align), 4);
    put(opt + 60, first_raw, 4);
    put(opt + 68, te[5], 2);
    const std::size_t count_at = opt + (wide ? 108 : 92);
    put(count_at, 16, 4);
    for (const auto& [directory, from] : {std::pair{5, 24}, std::pair{6, 32}}) {   // relocations, debug data
        put(count_at + 4 + static_cast<std::size_t>(directory) * 8, le64(te, static_cast<std::size_t>(from)), 8);
    }
    return out;
}

// ---- as text and as files -----------------------------------------------------------------------------------------------------------

namespace {

void write_node(std::string& out, const Node& n, unsigned level) {
    out += std::format("{}{:08X} {:>9}  {}{}", n.unpacked ? "+" : " ", n.offset, n.size, std::string(level * 2, ' '), n.name);
    if (n.kind == Kind::File) out += "  {" + n.guid + "}";
    if (!n.detail.empty()) out += ": " + n.detail;
    for (const std::string& p : n.problems) out += "  PROBLEM: " + p;
    out += '\n';
    for (const Node& c : n.children) write_node(out, c, level + 1);
}

std::string psp_entry_name(const amd_psp::Directory& d, const amd_psp::Entry& e) {
    const std::string name = amd_psp::type_name(d, e.type);
    std::string out = std::format("{:02X}", e.type);
    if (e.subprogram != 0) out += std::format(".{:X}", e.subprogram);
    if (d.mark[1] == 'B' && e.flags != 0) out += std::format("-{:04X}", e.flags);
    if (name.empty()) return out;
    out += " " + name;
    if (e.type == 0x66)   // processor microcode: the codename of the chip it is for (the body of the patch stays opaque)
        if (const auto mc = amd_psp::microcode(e.data); mc && !mc->codename.empty()) out += " " + mc->codename;
    return out;
}

}  // namespace

std::string contents_text(const Image& image) {
    std::string out = std::format("UEFI firmware, {} bytes: {} volumes, {} files, {} programs, {} variables, {} problems\n\n", image.size, image.volumes, image.files,
                                  image.programs.size(), image.variables.size(), image.problems);
    out += "Offset (+: in the unpacked data), size, what it is\n\n";
    for (const Node& n : image.nodes) write_node(out, n, 0);
    for (const amd_psp::Directory& d : image.psp) {
        out += std::format("\nAMD security processor, directory {} at {:08X}\n", d.mark, d.offset);
        for (const amd_psp::Entry& e : d.entries) {
            if (e.is_value) {
                out += std::format("  {:>8}            {}: value {:X}h\n", "", psp_entry_name(d, e), e.location);
                continue;
            }
            out += std::format("  {:>8} {:>9}  {}", e.present ? std::format("{:08X}", e.offset) : "-", e.size, psp_entry_name(d, e));
            if (e.type == 0x66)
                if (const auto mc = amd_psp::microcode(e.data); mc)
                    out += std::format(", {}, patch {:08X}, CPUID {:06X}{}", mc->date, mc->patch_id, mc->cpuid, mc->is_signed ? ", signed" : "");
            if (!e.version.empty()) out += ", version " + e.version;
            if (e.encrypted) out += ", encrypted";
            if (e.packed) out += std::format(", packed ({} bytes unpacked)", e.data.size());
            if (!e.problem.empty()) out += "  PROBLEM: " + e.problem;
            out += '\n';
        }
    }
    return out;
}

namespace {

std::string_view program_folder(std::uint8_t type) {
    switch (type) {
        case 0x03: return "sec";
        case 0x04: case 0x06: return "pei";
        case 0x05: case 0x07: return "dxe";
        case 0x08: return "pei-dxe";
        case 0x09: return "application";
        case 0x0A: case 0x0C: case 0x0D: case 0x0E: case 0x0F: return "smm";
        default: return "other";
    }
}

// What some data is, by its first bytes, as a file's extension.
std::string_view extension_of(ByteView d) {
    struct Mark {
        std::string_view bytes, extension;
    };
    static constexpr Mark kMarks[] = {{"\x89PNG", "png"}, {"\xFF\xD8\xFF", "jpg"}, {"GIF8", "gif"}, {"DSDT", "aml"}, {"SSDT", "aml"}, {"PK\x03\x04", "zip"}, {"MZ", "efi"}};
    for (const Mark& m : kMarks)
        if (starts_with(d, 0, m.bytes)) return m.extension;
    if (starts_with(d, 0, "BM") && try_get<std::uint32_t>(d, 2).value_or(0) == d.size()) return "bmp";
    if (d.size() > 0x1A && d[0] == 0x55 && d[1] == 0xAA && starts_with(d, le16(d, 0x18), "PCIR")) return "rom";
    return "bin";
}

// A name from the image as one part of a path.
std::string clean_name(std::string name) {
    for (char& c : name)
        if (std::string_view("/\\<>:\"|?*").find(c) != std::string_view::npos || static_cast<unsigned char>(c) < 32) c = '_';
    if (name.size() > 100) name.resize(100);
    while (!name.empty() && (name.back() == '.' || name.back() == ' ')) name.pop_back();
    return name.empty() ? std::string("unnamed") : name;
}

// Names for files that must differ without regard to case.
class Names {
public:
    std::string take(const std::string& folder, std::string name, std::string_view extension) {
        name = clean_name(std::move(name));
        for (int k = 1;; ++k) {
            std::string path = folder + "/" + name + (k == 1 ? "" : std::format("-{}", k)) + (extension.empty() ? "" : "." + std::string(extension));
            if (taken_.insert(text::lower(path)).second) return path;
        }
    }

private:
    std::set<std::string> taken_;
};

}  // namespace

std::optional<UefiVolume> UefiVolume::try_open(const std::filesystem::path& file) {
    std::error_code ec;
    if (std::filesystem::file_size(file, ec) > kLargestImage || ec) return std::nullopt;
    const Bytes whole = fs::read_file(file);
    if (!find(whole)) return std::nullopt;
    Image image = uefi::read(whole);

    UefiVolume v;
    v.label_ = "UEFI firmware";
    const auto number = [](std::string name, std::size_t n) { return media::BootField{std::move(name), std::to_string(n), static_cast<std::int64_t>(n)}; };
    v.boot_ = {number("image size", image.size), number("volumes", image.volumes), number("files", image.files), number("programs", image.programs.size()),
               number("variables", image.variables.size()), number("AMD directories", image.psp.size()), number("problems", image.problems)};
    Names names;
    std::set<std::string> folders;
    const auto add = [&](std::string path, Bytes data, std::uint64_t start) {
        for (std::size_t cut = path.find('/'); cut != std::string::npos; cut = path.find('/', cut + 1)) {
            if (!folders.insert(path.substr(0, cut)).second) continue;
            media::Entry e;
            e.path = e.short_name = path.substr(0, cut);
            e.is_dir = true;
            v.entries_.push_back(std::move(e));
            v.data_.emplace_back();
        }
        media::Entry e;
        e.path = e.short_name = std::move(path);
        e.size = data.size();
        e.start = start;
        v.entries_.push_back(std::move(e));
        v.data_.push_back(std::move(data));
    };
    add("contents.txt", to_bytes(contents_text(image)), 0);

    // programs: the same bytes under the same name once, however many volumes hold them
    std::multimap<std::string, std::size_t> by_name;
    for (Program& p : image.programs) {
        const std::string folder = "programs/" + std::string(program_folder(p.file_type)), key = folder + "/" + p.name;
        const auto [from, to] = by_name.equal_range(key);
        if (std::any_of(from, to, [&](const auto& other) { return v.data_[other.second] == p.data; })) continue;
        add(names.take(folder, p.name, "efi"), std::move(p.data), 0);
        by_name.emplace(key, v.data_.size() - 1);
    }

    // what the files hold besides programs
    const auto walk = [&](const auto& self, Node& n, const std::string& folder) -> void {
        std::string inside = folder;
        if (n.kind == Kind::File) {
            const std::string type = file_type_name(n.type);
            const std::string own = n.name.size() > type.size() ? n.name.substr(type.size() + 1) : n.guid;
            if (n.children.empty() && !n.data.empty()) {
                add(names.take("files", own, extension_of(n.data)), std::move(n.data), n.offset);
                return;
            }
            inside = "files/" + clean_name(own);
        } else if (!n.data.empty()) {
            const std::string_view extension = extension_of(n.data);
            const std::string at = std::format("{}{:08x}", n.unpacked ? "unpacked-" : "", n.offset);
            if (n.kind == Kind::Section) {
                std::string clean = names.take(inside.empty() ? "files" : inside, std::format("{}-{:02x}", at, n.type), extension);
                add(std::move(clean), std::move(n.data), n.offset);
            } else {
                add(names.take("other", at + "-" + n.name, extension), std::move(n.data), n.offset);
            }
        }
        for (Node& c : n.children) self(self, c, inside);
    };
    for (Node& n : image.nodes) walk(walk, n, {});

    for (Variable& x : image.variables) {
        const std::string store = std::format("variables/{}{:08x}{}", x.store_unpacked ? "unpacked-" : "", x.store, x.current ? "" : "/old");
        add(names.take(store, x.guid.empty() ? x.name : x.name + "-" + x.guid, "bin"), std::move(x.data), x.store);
    }
    for (amd_psp::Directory& d : image.psp) {
        const std::string folder = std::format("psp/{:08x}-{}", d.offset, d.mark.substr(1));
        for (amd_psp::Entry& e : d.entries)
            if (e.present && !is_blank(e.data)) {
                const std::string path = names.take(folder, psp_entry_name(d, e), "bin");   // before the move: the name reads e.data
                add(path, std::move(e.data), e.offset);
            }
    }
    return v;
}

Bytes UefiVolume::read(const media::Entry& entry) {
    for (std::size_t k = 0; k < entries_.size(); ++k)
        if (entries_[k].path == entry.path) return data_[k];
    throw NotFoundError(std::filesystem::path(entry.path), 0, "no such file in the firmware");
}

}  // namespace cb::formats::uefi
