#include "formats/capture/image_to_pe.hpp"

#include <algorithm>
#include <format>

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

    Reconstructed r;
    r.sections = L.n_sections;
    r.is_plus = L.is_plus;
    r.entry_rva = oep.value_or(L.entry_rva);
    r.note = std::format("file offset == rva, {} sections, entry {:#x}{}; imports not rebuilt (calls to other modules show as raw addresses)",
                         L.n_sections, r.entry_rva, oep ? " (overridden)" : "");
    r.file = std::move(file);
    return r;
}

}  // namespace cb::formats::capture
