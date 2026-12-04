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

// upx_tiny_upxd.exe is what UPX's own unpacker gives back (`upx -d`): unpack() gives back the same file, byte for byte.
// It is the original but for what UPX does not keep: the debug directory, the IAT directory and the import hints.
CB_TEST("formats.upx.unpack_gives_back_what_upx_d_does_byte_for_byte", [] {
    const upx::Unpacked u = upx::unpack(packed());
    const Bytes want = cb::fs::read_file(cb::testing::data_path("formats/testdata/upx_tiny_upxd.exe"));
    CB_CHECK_EQ(u.file.size(), want.size());
    std::size_t differ = 0, first = want.size();
    for (std::size_t k = 0; k < std::min(u.file.size(), want.size()); ++k)
        if (u.file[k] != want[k]) {
            ++differ;
            first = std::min(first, k);
        }
    CB_CHECK_EQ(differ, std::size_t{0});
    CB_CHECK_EQ(first, want.size());
    CB_CHECK_EQ(u.file.size(), static_cast<std::size_t>(u.header.u_file_size));
});

CB_TEST("formats.upx.ctok_unfilter_turns_back_calls_jumps_and_conditional_jumps", [] {
    // at 0: call to 0x20 (E8, operand 1); at 5: jz to 0x30 (0F 84, operand 7): stored big-endian as the target less one's own
    // place, and the operand's first byte the marker; an E8 whose operand does not start with the marker is left alone
    Bytes code = {0xE8, 0x00, 0x00, 0x00, 0x20, 0x0F, 0x84, 0x00, 0x00, 0x00, 0x30, 0xE8, 0x55, 0x01, 0x02, 0x03, 0x90, 0x90, 0x90, 0x90, 0x90};
    upx::unfilter(code, 0x49, 0x00, 0);
    CB_CHECK_EQ(le(code, 1, 4), std::uint64_t{0x20 - 1});   // target less (place of operand) = 0x20 - 1
    CB_CHECK_EQ(le(code, 7, 4), std::uint64_t{0x30 - 7});
    CB_CHECK_EQ(code[12], std::uint8_t{0x55});
    Bytes no_jcc = {0x0F, 0x84, 0x00, 0x00, 0x00, 0x30, 0x90, 0x90, 0x90, 0x90, 0x90};
    upx::unfilter(no_jcc, 0x46, 0x00, 0);   // 0x46: calls and jumps only
    CB_CHECK_EQ(be(no_jcc, 2, 4), std::uint64_t{0x30});
    CB_CHECK_THROWS_AS(cb::FormatError, upx::unfilter(code, 0x36, 0x00, 0));   // (ctoj: not one a Windows file carries)
});

// The same program built 32-bit (Visual C++ x86 /O1 /MD) and packed with every filter UPX's win32/pe packer tries
// (`upx --nrv2b -9 --filter=0xNN`: upx_tiny32_fNN.exe): each unpacks to what `upx -d` gives back, which is one file for all
// of them (upx_tiny32_upxd.exe).
CB_TEST("formats.upx.a_32_bit_program_unpacks_byte_for_byte_whatever_its_filter", [] {
    const Bytes want = cb::fs::read_file(cb::testing::data_path("formats/testdata/upx_tiny32_upxd.exe"));
    for (const char* id : {"11", "12", "13", "14", "15", "16", "24", "25", "26", "46", "49"}) {
        const Bytes file = cb::fs::read_file(cb::testing::data_path(std::string("formats/testdata/upx_tiny32_f") + id + ".exe"));
        const auto h = upx::find_pack_header(file);
        CB_CHECK(h.has_value());
        CB_CHECK_EQ(static_cast<int>(h->filter), std::stoi(id, nullptr, 16));
        const upx::Unpacked u = upx::unpack(file);
        if (u.file != want) std::fprintf(stderr, "  (filter 0x%s: %zu bytes, %s)\n", id, u.file.size(), u.file.size() == want.size() ? "bytes differ" : "size differs");
        CB_CHECK(u.file == want);
    }
});

// A program with resources (upx_tiny_res.rc: an icon of two images, a string table, raw data, version information, and the
// manifest the linker embeds), and a DLL with two exports and a forwarder (upx_tiny_dll.c, /EXPORT:Snooze=KERNEL32.Sleep),
// 64- and 32-bit: UPX moves the resources it keeps uncompressed and the DLL's exports; each unpacks to what `upx -d` gives.
CB_TEST("formats.upx.resources_and_exports_come_back_where_they_were", [] {
    for (const char* name : {"upx_tiny_res", "upx_tiny_dll64", "upx_tiny_dll32"}) {
        const std::string ext = std::string(name) == "upx_tiny_res" ? ".exe" : ".dll";
        const Bytes file = cb::fs::read_file(cb::testing::data_path(std::string("formats/testdata/") + name + "_packed" + ext));
        const Bytes want = cb::fs::read_file(cb::testing::data_path(std::string("formats/testdata/") + name + "_upxd" + ext));
        const upx::Unpacked u = upx::unpack(file);
        if (u.file != want) {
            std::size_t first = 0;
            while (first < std::min(u.file.size(), want.size()) && u.file[first] == want[first]) ++first;
            std::fprintf(stderr, "  (%s: %zu bytes, want %zu; first difference at %#zx)\n", name, u.file.size(), want.size(), first);
        }
        CB_CHECK(u.file == want);
    }
});

// The same programs packed with UCL's other methods (`upx --nrv2d -9`, `--nrv2e -9`: what UPX picks at its highest levels):
// the program that comes back does not depend on the method.
CB_TEST("formats.upx.nrv2d_nrv2e_and_lzma_unpack_to_the_same_program", [] {
    const struct {
        const char* packed;
        const char* want;
        std::uint8_t method;
    } cases[] = {{"upx_tiny_nrv2d.exe", "upx_tiny_upxd.exe", upx::kNrv2dLe32},
                 {"upx_tiny_nrv2e.exe", "upx_tiny_upxd.exe", upx::kNrv2eLe32},
                 {"upx_tiny32_nrv2d.exe", "upx_tiny32_upxd.exe", upx::kNrv2dLe32},
                 {"upx_tiny32_nrv2e.exe", "upx_tiny32_upxd.exe", upx::kNrv2eLe32},
                 // (`upx --lzma -9` of upx_tiny.c with a 32 KB table, table[k] = ((k * k) >> 3) & 0xFF, printed at
                 // table[argc * 977 % 32768] before the words: LZMA's loader is too large for the tiny program to shrink)
                 {"upx_tiny_big_lzma.exe", "upx_tiny_big_upxd.exe", upx::kLzma}};
    for (const auto& c : cases) {
        const Bytes file = cb::fs::read_file(cb::testing::data_path(std::string("formats/testdata/") + c.packed));
        const auto h = upx::find_pack_header(file);
        CB_CHECK(h.has_value() && h->method == c.method);
        CB_CHECK(upx::unpack(file).file == cb::fs::read_file(cb::testing::data_path(std::string("formats/testdata/") + c.want)));
    }
    CB_CHECK_THROWS_AS(cb::FormatError, (void)upx::nrv_decompress(ByteView{}, 0, upx::kLzma));
});

CB_TEST("formats.upx.a_size_no_file_holds_is_refused_before_it_is_reserved", [] {
    try {
        (void)upx::nrv2b_decompress(Bytes(8, 0), std::size_t{1} << 31);
        CB_CHECK(false);
    } catch (const cb::FormatError& e) {
        CB_CHECK(std::string_view(e.what()).find("more than any real file") != std::string_view::npos);
    }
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
