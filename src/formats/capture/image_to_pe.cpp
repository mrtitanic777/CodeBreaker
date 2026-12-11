#include "formats/capture/image_to_pe.hpp"

#include <algorithm>
#include <format>
#include <map>
#include <unordered_map>

#include "core/bytes_read.hpp"
#include "core/error.hpp"

namespace cb::formats::capture {

namespace {

constexpr const char* kReader = "capture";

// The PE header offsets this reconstruction reads and writes (from the module base / file start).
struct Layout {
    std::uint32_t pe = 0;          // e_lfanew: the "PE\0\0" offset
    std::uint32_t coff = 0;        // the COFF file header (pe + 4)
    std::uint32_t opt = 0;         // the optional header (coff + 20)
    std::uint16_t n_sections = 0;
    std::uint16_t opt_size = 0;
    std::uint32_t sections = 0;    // the section table (opt + opt_size)
    bool is_plus = false;
    std::uint32_t section_alignment = 0;
    std::uint32_t size_of_image = 0;
    std::uint32_t entry_rva = 0;
};

Layout read_layout(ByteView d) {
    if (d.size() < 0x40 || d[0] != 'M' || d[1] != 'Z') throw FormatError(kReader, 0, "captured image has no MZ header");
    Layout L;
    L.pe = cb::endian::le32(d, 0x3C);
    if (L.pe + 24 + 2 > d.size() || d[L.pe] != 'P' || d[L.pe + 1] != 'E' || d[L.pe + 2] != 0 || d[L.pe + 3] != 0)
        throw FormatError(kReader, L.pe, "captured image has no PE signature");
    L.coff = L.pe + 4;
    L.n_sections = cb::endian::le16(d, L.coff + 2);
    L.opt_size = cb::endian::le16(d, L.coff + 16);
    L.opt = L.coff + 20;
    if (L.opt + 2 > d.size()) throw TruncatedError(kReader, L.opt, 2, d.size() - std::min<std::size_t>(L.opt, d.size()));
    const std::uint16_t magic = cb::endian::le16(d, L.opt);
    L.is_plus = magic == 0x20b;
    if (magic != 0x10b && magic != 0x20b) throw FormatError(kReader, L.opt, "captured image optional header is neither PE32 nor PE32+");
    L.entry_rva = cb::endian::le32(d, L.opt + 16);
    L.section_alignment = cb::endian::le32(d, L.opt + 32);
    L.size_of_image = cb::endian::le32(d, L.opt + 56);
    L.sections = L.opt + L.opt_size;
    if (L.sections + 40ull * L.n_sections > d.size()) throw TruncatedError(kReader, L.sections, 40ull * L.n_sections, d.size() - std::min<std::size_t>(L.sections, d.size()));
    return L;
}

void put16(Bytes& b, std::size_t at, std::uint16_t v) { b[at] = std::uint8_t(v); b[at + 1] = std::uint8_t(v >> 8); }
void put32(Bytes& b, std::size_t at, std::uint32_t v) { for (int i = 0; i < 4; ++i) b[at + i] = std::uint8_t(v >> (8 * i)); }

std::uint32_t round_up(std::uint32_t v, std::uint32_t a) { return a == 0 ? v : (v + a - 1) / a * a; }

// Write a thunk value, 4 bytes in a PE32, 8 in a PE32+.
void put_thunk(Bytes& b, std::size_t at, std::uint64_t v, bool is_plus) {
    put32(b, at, std::uint32_t(v));
    if (is_plus) put32(b, at + 4, std::uint32_t(v >> 32));
}

// Rebuild a clean import directory from the resolved IAT slots and append it as a new section. Returns the number of slots
// named, 0 when nothing could be added (no imports, or no room for another section header). Standard descriptors with an
// import-name table; FirstThunk is the real IAT rva, so the reader and the decompiler name the very slots the code calls.
std::uint16_t append_imports(Bytes& file, const Layout& L, std::vector<ImportThunk> imports) {
    if (imports.empty()) return 0;
    const std::uint32_t align = L.section_alignment == 0 ? 0x1000 : L.section_alignment;
    const std::uint32_t width = L.is_plus ? 8 : 4;
    const std::uint64_t ord_flag = L.is_plus ? 0x8000000000000000ull : 0x80000000ull;

    // One descriptor per contiguous run of same-dll slots at stride `width` (so each FirstThunk array is contiguous).
    std::sort(imports.begin(), imports.end(), [](const ImportThunk& a, const ImportThunk& b) { return a.iat_rva < b.iat_rva; });
    struct Group { std::string dll; std::size_t first = 0, count = 0; };
    std::vector<Group> groups;
    for (std::size_t i = 0; i < imports.size(); ++i) {
        const bool joins = !groups.empty() && groups.back().dll == imports[i].dll &&
                           imports[i].iat_rva == imports[groups.back().first + groups.back().count - 1].iat_rva + width;
        if (joins) ++groups.back().count;
        else groups.push_back({imports[i].dll, i, 1});
    }

    // The new section's rva, and the offsets of the parts within its blob.
    const std::uint32_t sec_rva = round_up(L.size_of_image, align);
    const std::uint32_t desc_bytes = std::uint32_t((groups.size() + 1) * 20);
    std::uint32_t cursor = desc_bytes;
    std::vector<std::uint32_t> int_off(groups.size());
    for (std::size_t g = 0; g < groups.size(); ++g) { int_off[g] = cursor; cursor += std::uint32_t((groups[g].count + 1) * width); }

    // Hint/name entries (deduped by name) and dll-name strings (deduped), each at its blob offset.
    std::unordered_map<std::string, std::uint32_t> name_off, dll_off;
    const auto intern_name = [&](const std::string& s) -> std::uint32_t {
        auto it = name_off.find(s);
        if (it != name_off.end()) return it->second;
        const std::uint32_t at = cursor;
        cursor += std::uint32_t(2 + s.size() + 1);
        if (cursor & 1) ++cursor;    // hint/name entries are word-aligned
        name_off.emplace(s, at);
        return at;
    };
    for (const ImportThunk& t : imports)
        if (!t.by_ordinal) intern_name(t.name);
    const auto intern_dll = [&](const std::string& s) -> std::uint32_t {
        auto it = dll_off.find(s);
        if (it != dll_off.end()) return it->second;
        const std::uint32_t at = cursor;
        cursor += std::uint32_t(s.size() + 1);
        dll_off.emplace(s, at);
        return at;
    };
    for (const Group& g : groups) intern_dll(g.dll);

    const std::uint32_t blob_bytes = cursor;
    Bytes blob(blob_bytes, 0);
    for (std::size_t g = 0; g < groups.size(); ++g) {
        const std::uint32_t d = std::uint32_t(g * 20);
        put32(blob, d + 0, sec_rva + int_off[g]);                 // OriginalFirstThunk (INT)
        put32(blob, d + 12, sec_rva + dll_off[groups[g].dll]);    // Name
        put32(blob, d + 16, imports[groups[g].first].iat_rva);    // FirstThunk (the real IAT rva)
        std::uint32_t thunk = int_off[g];
        for (std::size_t k = 0; k < groups[g].count; ++k, thunk += width) {
            const ImportThunk& t = imports[groups[g].first + k];
            put_thunk(blob, thunk, t.by_ordinal ? (ord_flag | t.ordinal) : std::uint64_t(sec_rva + intern_name(t.name)), L.is_plus);
        }   // the INT array ends at an already-zero terminator thunk
    }
    for (const auto& [name, at] : name_off) std::copy(name.begin(), name.end(), blob.begin() + at + 2);  // hint stays 0
    for (const auto& [dll, at] : dll_off) std::copy(dll.begin(), dll.end(), blob.begin() + at);

    // Add a section header, if the table has room before the first section's data.
    const std::uint32_t sections_end = L.sections + 40u * L.n_sections;
    std::uint32_t first_sec_rva = L.size_of_image;
    for (std::uint16_t i = 0; i < L.n_sections; ++i) first_sec_rva = std::min(first_sec_rva, cb::endian::le32(file, L.sections + 40u * i + 12));
    if (sections_end + 40 > first_sec_rva) return 0;   // no room for another section header

    const char* sname = ".cbimp";
    for (std::size_t i = 0; i < 8; ++i) file[sections_end + i] = i < 6 ? std::uint8_t(sname[i]) : 0;
    put32(file, sections_end + 8, blob_bytes);                      // VirtualSize
    put32(file, sections_end + 12, sec_rva);                        // VirtualAddress
    put32(file, sections_end + 16, round_up(blob_bytes, align));    // SizeOfRawData
    put32(file, sections_end + 20, sec_rva);                        // PointerToRawData == rva
    put32(file, sections_end + 36, 0xC0000040);                     // initialized data | read | write

    put16(file, L.coff + 2, std::uint16_t(L.n_sections + 1));                 // NumberOfSections
    put32(file, L.opt + 56, sec_rva + round_up(blob_bytes, align));           // SizeOfImage
    put32(file, L.opt + 60, round_up(sections_end + 40, align));              // SizeOfHeaders covers the new entry

    const std::uint32_t dd_base = L.opt + (L.is_plus ? 112 : 96);
    const std::uint32_t n_dirs_at = L.opt + (L.is_plus ? 108 : 92);
    if (cb::endian::le32(file, n_dirs_at) <= 1) put32(file, n_dirs_at, 16);   // ensure directory[1] is in range
    put32(file, dd_base + 1 * 8 + 0, sec_rva);                                // IMAGE_DIRECTORY_ENTRY_IMPORT rva
    put32(file, dd_base + 1 * 8 + 4, desc_bytes);                             // ... size

    file.resize(sec_rva, 0);
    file.resize(sec_rva + round_up(blob_bytes, align), 0);
    std::copy(blob.begin(), blob.end(), file.begin() + sec_rva);
    return std::uint16_t(imports.size());
}

}  // namespace

Bytes build_virtual_image(const CapturedImage& img) {
    if (!img.virtual_image.empty()) return img.virtual_image;
    if (img.regions.empty()) throw FormatError(kReader, 0, "captured image is empty");
    // The header page is whichever region covers rva 0.
    const Region* head = nullptr;
    for (const Region& r : img.regions)
        if (r.rva == 0) head = &r;
    if (head == nullptr) throw FormatError(kReader, 0, "captured image has no region at rva 0 (no header page)");
    const Layout L = read_layout(head->bytes);
    Bytes flat(L.size_of_image, 0);
    for (const Region& r : img.regions) {
        if (r.rva >= flat.size()) continue;
        const std::size_t n = std::min<std::size_t>(r.bytes.size(), flat.size() - r.rva);
        std::copy_n(r.bytes.begin(), n, flat.begin() + r.rva);
    }
    return flat;
}

Reconstructed reconstruct(const CapturedImage& img, std::optional<std::uint32_t> oep) {
    Bytes file = build_virtual_image(img);
    const Layout L = read_layout(file);
    if (file.size() < L.size_of_image) throw TruncatedError(kReader, 0, L.size_of_image, file.size());
    file.resize(L.size_of_image, 0);

    const std::uint32_t align = L.section_alignment == 0 ? 0x1000 : L.section_alignment;
    // File offset == RVA: make the file alignment the section alignment, and the headers cover the first aligned block.
    put32(file, L.opt + 36, align);                 // FileAlignment
    put32(file, L.opt + 60, round_up(L.sections + 40u * L.n_sections, align));   // SizeOfHeaders
    if (oep) put32(file, L.opt + 16, *oep);          // AddressOfEntryPoint

    for (std::uint16_t i = 0; i < L.n_sections; ++i) {
        const std::uint32_t s = L.sections + 40u * i;
        const std::uint32_t vaddr = cb::endian::le32(file, s + 12);
        const std::uint32_t vsize = cb::endian::le32(file, s + 8);
        put32(file, s + 16, round_up(vsize, align));  // SizeOfRawData <- VirtualSize (aligned)
        put32(file, s + 20, vaddr);                    // PointerToRawData <- VirtualAddress
    }

    const std::uint16_t rebuilt = append_imports(file, L, img.imports);

    Reconstructed r;
    r.sections = std::uint16_t(L.n_sections + (rebuilt ? 1 : 0));
    r.is_plus = L.is_plus;
    r.entry_rva = oep.value_or(L.entry_rva);
    r.imports_rebuilt = rebuilt;
    r.note = std::format("file offset == rva, {} sections, entry {:#x}{}; {}",
                         r.sections, r.entry_rva, oep ? " (overridden)" : "",
                         rebuilt ? std::format("{} imports rebuilt into a .cbimp directory", rebuilt)
                                 : (img.imports.empty() ? "imports not rebuilt (calls to other modules show as raw addresses)"
                                                        : "imports resolved but no room for a directory section"));
    r.file = std::move(file);
    return r;
}

}  // namespace cb::formats::capture
