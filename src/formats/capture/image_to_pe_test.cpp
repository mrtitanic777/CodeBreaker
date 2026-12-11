// Tests of formats/capture/image_to_pe on a hand-built virtual-layout image: a reconstructed PE must have file offset == rva
// (so formats::pe::Image reads it), its sections' raw pointers and sizes set to their virtual ones, and the entry overridable.
#include "formats/capture/image_to_pe.hpp"

#include "core/bytes_read.hpp"
#include "core/error.hpp"
#include "core/testing.hpp"
#include "formats/pe.hpp"

namespace capture = cb::formats::capture;
namespace pe = cb::formats::pe;
using cb::Bytes;

namespace {

void put16(Bytes& b, std::size_t at, std::uint16_t v) { b[at] = std::uint8_t(v); b[at + 1] = std::uint8_t(v >> 8); }
void put32(Bytes& b, std::size_t at, std::uint32_t v) { for (int i = 0; i < 4; ++i) b[at + i] = std::uint8_t(v >> (8 * i)); }

// A minimal 32-bit PE already in virtual layout: MZ at 0, PE at 0x80, one 0x1000-aligned code section at rva 0x1000.
// SizeOfImage 0x3000. The code section holds a recognizable byte at its start.
capture::CapturedImage sample(std::uint32_t entry_rva = 0x1000) {
    Bytes v(0x3000, 0);
    v[0] = 'M'; v[1] = 'Z';
    const std::uint32_t pe = 0x80;
    put32(v, 0x3C, pe);
    v[pe] = 'P'; v[pe + 1] = 'E';
    const std::uint32_t coff = pe + 4;
    put16(v, coff + 0, 0x14c);      // machine x86
    put16(v, coff + 2, 1);          // n_sections
    put16(v, coff + 16, 0xE0);      // opt_size
    const std::uint32_t opt = coff + 20;
    put16(v, opt, 0x10b);           // PE32
    put32(v, opt + 16, entry_rva);  // AddressOfEntryPoint
    put32(v, opt + 28, 0x400000);   // ImageBase (low 4 of 8 at +28 for PE32)
    put32(v, opt + 32, 0x1000);     // SectionAlignment
    put32(v, opt + 36, 0x200);      // FileAlignment (the "wrong" one capture must fix)
    put32(v, opt + 56, 0x3000);     // SizeOfImage
    put32(v, opt + 60, 0x400);      // SizeOfHeaders (ditto)
    const std::uint32_t sect = opt + 0xE0;
    const char* name = ".text";
    for (std::size_t i = 0; i < 5; ++i) v[sect + i] = std::uint8_t(name[i]);
    put32(v, sect + 8, 0x40);       // VirtualSize
    put32(v, sect + 12, 0x1000);    // VirtualAddress
    put32(v, sect + 16, 0x40);      // SizeOfRawData (pre-fix; capture rounds to alignment)
    put32(v, sect + 20, 0x999);     // PointerToRawData (the "wrong" one capture must set to the rva)
    put32(v, sect + 36, 0x60000020);// code | execute | read
    v[0x1000] = 0xC3;               // a `ret` at the entry
    capture::CapturedImage img;
    img.image_base = 0x400000;
    img.virtual_image = std::move(v);
    return img;
}

CB_TEST("formats.capture.reconstruct_makes_file_offset_equal_rva", [] {
    const capture::Reconstructed r = capture::reconstruct(sample());
    CB_CHECK_EQ(r.sections, std::uint16_t{1});
    CB_CHECK(!r.is_plus);
    // The section's raw pointer/size now equal its virtual address/size (rounded to section alignment).
    const std::uint32_t sect = 0x80 + 4 + 20 + 0xE0;
    CB_CHECK_EQ(cb::endian::le32(r.file, sect + 20), std::uint32_t{0x1000});   // PointerToRawData == VirtualAddress
    CB_CHECK_EQ(cb::endian::le32(r.file, sect + 16), std::uint32_t{0x1000});   // SizeOfRawData == VirtualSize rounded to 0x1000
    CB_CHECK_EQ(cb::endian::le32(r.file, 0x80 + 4 + 20 + 36), std::uint32_t{0x1000});  // FileAlignment == SectionAlignment
});

CB_TEST("formats.capture.the_reconstructed_pe_is_one_the_reader_reads", [] {
    const capture::Reconstructed r = capture::reconstruct(sample());
    const pe::Image image = pe::Image::parse(r.file);
    CB_CHECK_EQ(image.header().machine, std::uint16_t{0x14c});
    CB_CHECK_EQ(image.header().entry_rva, std::uint32_t{0x1000});
    // read_rva resolves because file offset == rva: the `ret` byte is there.
    const auto code = image.read_rva(0x1000, 1);
    CB_CHECK(code.has_value());
    CB_CHECK_EQ((*code)[0], std::uint8_t{0xC3});
});

CB_TEST("formats.capture.oep_override_sets_the_entry", [] {
    const capture::Reconstructed r = capture::reconstruct(sample(), std::uint32_t{0x1234});
    CB_CHECK_EQ(r.entry_rva, std::uint32_t{0x1234});
    CB_CHECK_EQ(cb::endian::le32(r.file, 0x80 + 4 + 20 + 16), std::uint32_t{0x1234});
});

CB_TEST("formats.capture.regions_flatten_to_the_virtual_image", [] {
    capture::CapturedImage img = sample();
    Bytes head(0x1000, 0);
    std::copy_n(img.virtual_image.begin(), 0x1000, head.begin());
    Bytes code(0x40, 0);
    code[0] = 0xC3;
    capture::CapturedImage pieces;
    pieces.image_base = img.image_base;
    pieces.regions.push_back({0, std::move(head)});
    pieces.regions.push_back({0x1000, std::move(code)});
    const capture::Reconstructed r = capture::reconstruct(pieces);
    const pe::Image image = pe::Image::parse(r.file);
    const auto c = image.read_rva(0x1000, 1);
    CB_CHECK(c.has_value());
    CB_CHECK_EQ((*c)[0], std::uint8_t{0xC3});
});

CB_TEST("formats.capture.an_image_with_no_pe_header_is_a_format_error", [] {
    capture::CapturedImage img;
    img.virtual_image = Bytes(0x100, 0);
    CB_CHECK_THROWS_AS(cb::FormatError, capture::reconstruct(img));
});

// Resolved IAT slots must come back out of the reconstructed PE as named imports the reader reads: a fresh .cbimp directory,
// one extra section, and each slot (image_base + iat_rva) tied to its dll + symbol. The IAT slots sit inside .text (rva 0x1010).
CB_TEST("formats.capture.reconstruct_rebuilds_the_import_directory", [] {
    capture::CapturedImage img = sample();
    img.imports = {
        {0x1010, "KERNEL32.dll", "ExitProcess", 0, false},
        {0x1014, "KERNEL32.dll", "GetStdHandle", 0, false},
        {0x1018, "USER32.dll", "", 0x2710, true},   // by ordinal
    };
    const capture::Reconstructed r = capture::reconstruct(img);
    CB_CHECK_EQ(r.imports_rebuilt, std::uint16_t{3});
    CB_CHECK_EQ(r.sections, std::uint16_t{2});   // .text + .cbimp

    const pe::Image image = pe::Image::parse(r.file);
    const std::vector<pe::Import> imps = image.imports();
    CB_CHECK_EQ(imps.size(), std::size_t{3});
    // Slots are image_base + iat_rva, in rva order; names/dll as resolved. By-ordinal reads as "#<ordinal>".
    CB_CHECK_EQ(imps[0].slot_va, std::uint64_t{0x400000 + 0x1010});
    CB_CHECK_EQ(imps[0].dll, std::string{"KERNEL32.dll"});
    CB_CHECK_EQ(imps[0].name, std::string{"ExitProcess"});
    CB_CHECK_EQ(imps[1].name, std::string{"GetStdHandle"});
    CB_CHECK_EQ(imps[2].slot_va, std::uint64_t{0x400000 + 0x1018});
    CB_CHECK_EQ(imps[2].dll, std::string{"USER32.dll"});
    CB_CHECK_EQ(imps[2].name, std::string{"#10000"});
});

CB_TEST("formats.capture.no_resolved_imports_leaves_the_image_as_before", [] {
    const capture::Reconstructed r = capture::reconstruct(sample());   // imports empty
    CB_CHECK_EQ(r.imports_rebuilt, std::uint16_t{0});
    CB_CHECK_EQ(r.sections, std::uint16_t{1});
    CB_CHECK(pe::Image::parse(r.file).imports().empty());
});

}  // namespace
