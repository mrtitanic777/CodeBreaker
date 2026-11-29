// Tests of cb/formats/upx on a small x64 program (testdata/upx_tiny.c, built with Visual C++ /O1 /MD: upx_tiny.exe) and
// the same program packed by UPX 4.2.4 (`upx --nrv2b -9`: upx_tiny_nrv2b.exe). UPX lays the decompressed program out by
// its sections' addresses from the first one's, and its filter rewrites only the calls and jumps of code: a section of
// data comes back as the original has it, byte for byte.
#include "formats/upx.hpp"

#include <algorithm>
#include <set>

#include "core/error.hpp"
#include "core/fs.hpp"
#include "core/testing.hpp"
#include "formats/pe.hpp"

namespace upx = cb::formats::upx;
namespace pe = cb::formats::pe;
using cb::Bytes;
using cb::ByteView;

namespace {

Bytes packed() { return cb::fs::read_file(cb::testing::data_path("formats/testdata/upx_tiny_nrv2b.exe")); }
Bytes original() { return cb::fs::read_file(cb::testing::data_path("formats/testdata/upx_tiny.exe")); }

std::uint64_t le(ByteView b, std::size_t at, int n) {
    std::uint64_t v = 0;
    for (int k = n - 1; k >= 0; --k) v = v << 8 | b[at + static_cast<std::size_t>(k)];
    return v;
}
std::uint64_t be(ByteView b, std::size_t at, int n) {
    std::uint64_t v = 0;
    for (int k = 0; k < n; ++k) v = v << 8 | b[at + static_cast<std::size_t>(k)];
    return v;
}

// The RVAs of the original's 64-bit absolute addresses (DIR64 base relocations), read from its .reloc section.
std::set<std::uint32_t> dir64_sites(ByteView file, const pe::Section& reloc) {
    std::set<std::uint32_t> out;
    for (std::size_t p = reloc.raw_ptr; p + 8 <= static_cast<std::size_t>(reloc.raw_ptr) + reloc.virtual_size;) {
        const auto page = static_cast<std::uint32_t>(le(file, p, 4));
        const auto size = static_cast<std::size_t>(le(file, p + 4, 4));
        if (size < 8) break;
        for (std::size_t e = p + 8; e + 2 <= p + size; e += 2) {
            const auto entry = static_cast<std::uint32_t>(le(file, e, 2));
            if (entry >> 12 == 10) out.insert(page + (entry & 0x0FFF));
        }
        p += size;
    }
    return out;
}

}  // namespace

CB_TEST("formats.upx.the_pack_header_says_how_the_program_was_packed", [] {
    const Bytes file = packed();
    const auto h = upx::find_pack_header(file);
    CB_CHECK(h.has_value());
    CB_CHECK(h->version >= 10);
    CB_CHECK_EQ(h->method, upx::kNrv2bLe32);
    CB_CHECK_EQ(h->u_file_size, static_cast<std::uint32_t>(original().size()));   // the original file's size
    CB_CHECK(h->c_len < h->u_len);
});

CB_TEST("formats.upx.a_program_not_packed_or_a_damaged_header_has_no_pack_header", [] {
    CB_CHECK(!upx::find_pack_header(original()).has_value());
    Bytes file = packed();
    const auto h = upx::find_pack_header(file);
    CB_CHECK(h.has_value());
    file[h->at + 16] ^= 1;   // u_len changed: the checksum no longer holds
    CB_CHECK(!upx::find_pack_header(file).has_value());
});

// Each address a relocation names is kept big-endian, less the image base and the first section's address (an offset
// into the decompressed program: what compresses best); the loader turns it back. What UPX's loader rebuilds itself is
// cleared: the debug directory, and the import tables (from the import directory to the end of its section, where Visual
// C++ puts the descriptors, the name tables and the names) hold the original's bytes or zeros -- but for each descriptor's
// Name, the DLL names it keeps in an order of its own. Every other byte of data is the original's.
CB_TEST("formats.upx.nrv2b_gives_back_the_program_its_data_byte_for_byte", [] {
    const Bytes file = packed();
    const auto h = upx::find_pack_header(file);
    CB_CHECK(h.has_value());
    const Bytes out = upx::decompress(file, *h);
    CB_CHECK_EQ(out.size(), static_cast<std::size_t>(h->u_len));
    const Bytes before = original();
    const pe::Image image = pe::Image::parse(before);
    const std::uint32_t first = image.sections().front().virtual_address;
    const std::uint64_t base = image.optional_header().image_base;
    std::set<std::uint32_t> sites;
    for (const pe::Section& s : image.sections())
        if (s.name == ".reloc") sites = dir64_sites(before, s);
    CB_CHECK(!sites.empty());
    const pe::DataDirectory imports = image.directory(1), debug = image.directory(6);
    std::uint32_t imports_end = imports.rva + imports.size;
    for (const pe::Section& s : image.sections())
        if (imports.rva >= s.virtual_address && imports.rva < s.virtual_address + s.virtual_size) imports_end = s.virtual_address + s.virtual_size;
    const auto cleared = [&](std::uint32_t rva) {
        return (rva >= debug.rva && rva < debug.rva + debug.size) || (rva >= imports.rva && rva < imports_end);
    };
    // the descriptors' Name fields (20 bytes a descriptor, Name at +12), up to the all-zero one that ends them
    const auto file_of = [&](std::uint32_t rva) { return static_cast<std::size_t>(*image.rva_to_offset(rva)); };
    const auto empty = [&](std::uint32_t d) {
        return std::all_of(before.begin() + static_cast<std::ptrdiff_t>(file_of(d)), before.begin() + static_cast<std::ptrdiff_t>(file_of(d) + 20),
                           [](std::uint8_t v) { return v == 0; });
    };
    std::set<std::uint32_t> name_fields;
    std::multiset<std::uint64_t> names_before, names_after;
    for (std::uint32_t d = imports.rva; !empty(d); d += 20) {
        name_fields.insert(d + 12);
        names_before.insert(le(before, file_of(d) + 12, 4));
        names_after.insert(le(out, d + 12 - first, 4));
    }
    CB_CHECK(names_before.size() >= 2);
    CB_CHECK(names_before == names_after);
    std::size_t same = 0, moved = 0;
    for (const pe::Section& s : image.sections()) {
        if (s.is_code() || s.name == ".reloc") continue;   // (the filter rewrites code's calls and jumps; the relocations are UPX's own)
        const std::size_t n = std::min<std::size_t>(s.virtual_size, s.raw_size);
        for (std::size_t k = 0; k < n;) {
            const auto rva = static_cast<std::uint32_t>(s.virtual_address + k);
            const std::size_t at = rva - first;
            CB_CHECK(at + 1 <= out.size());
            if (sites.contains(rva) && k + 8 <= n) {
                CB_CHECK_EQ(be(out, at, 8), le(before, s.raw_ptr + k, 8) - base - first);
                k += 8;
                ++moved;
            } else if (name_fields.contains(rva) && k + 4 <= n) {
                k += 4;   // (compared as a set above)
            } else if (cleared(rva)) {
                CB_CHECK(out[at] == before[s.raw_ptr + k] || out[at] == 0);
                ++k;
            } else {
                CB_CHECK_EQ(out[at], before[s.raw_ptr + k]);
                ++k;
                ++same;
            }
        }
    }
    CB_CHECK(same > 1000);
    CB_CHECK(moved >= 8);   // (words[] alone is eight)
});

CB_TEST("formats.upx.a_damaged_stream_is_refused", [] {
    Bytes file = packed();
    const auto h = upx::find_pack_header(file);
    CB_CHECK(h.has_value());
    const pe::Image image = pe::Image::parse(file);
    std::uint32_t raw = 0;
    for (const pe::Section& s : image.sections())
        if (s.raw_size > 0) {
            raw = s.raw_ptr;
            break;
        }
    file[raw + 100] ^= 0x55;   // the stream no longer has the header's checksum
    CB_CHECK_THROWS_AS(cb::FormatError, (void)upx::decompress(file, *h));
    const Bytes good = packed();
    const ByteView stream = ByteView(good).subspan(raw, h->c_len);
    CB_CHECK_THROWS_AS(cb::FormatError, (void)upx::nrv2b_decompress(stream.first(stream.size() / 2), h->u_len));   // cut short
    CB_CHECK_THROWS_AS(cb::FormatError, (void)upx::nrv2b_decompress(stream, h->u_len - 1));                        // less room than it needs
});
