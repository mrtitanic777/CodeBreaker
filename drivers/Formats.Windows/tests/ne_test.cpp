// Tests of formats/ne.hpp on real Windows 95 16-bit modules (testdata/): LZEXPAND.DLL (a library with 12 segments,
// relocations of every use, imported and exported names) and CHARMAP.EXE (resources).
//
// Behaviour pinned here: an alignment shift whose result does not fit 63 bits is a FormatError;
// `standalone` lays out with 16-bit sector numbers and says so (FormatError) when the image
// does not fit.
#include "formats/ne.hpp"

#include <array>

#include "core/fs.hpp"
#include "core/io.hpp"
#include "core/testing.hpp"

using namespace cb;
namespace ne = cb::formats::ne;

namespace {

Bytes testdata(const char* name) { return fs::read_file(testing::data_path(std::string("formats/testdata/") + name)); }

std::vector<std::string> names_of(const std::vector<ne::Name>& v) {
    std::vector<std::string> out;
    for (const auto& n : v) out.push_back(n.name + ":" + std::to_string(n.ordinal));
    return out;
}

}  // namespace

CB_TEST("formats.ne.header_and_names", [] {
    auto m = ne::Module::open(testdata("lzexpand.dll"));
    const ne::Header& h = m.header();
    CB_CHECK_EQ(m.ne_offset(), std::uint64_t{128});
    CB_CHECK_EQ(h.segment_count, 12);
    CB_CHECK_EQ(h.module_ref_count, 2);
    CB_CHECK_EQ(h.alignment_shift, 4);
    CB_CHECK_EQ(h.flags, 0x8301);
    CB_CHECK_EQ(h.entry_table_offset, 0xED);
    CB_CHECK_EQ(h.entry_table_length, 0xB7);
    CB_CHECK_EQ(m.module_name(), "LZEXPAND");
    const std::vector<std::string> resident = {"LZEXPAND:0", "WEP:11", "___EXPORTEDSTUB:12"};
    CB_CHECK(names_of(m.resident_names()) == resident);
    const auto nonresident = m.nonresident_names();
    CB_CHECK_EQ(nonresident.size(), std::size_t{11});
    CB_CHECK_EQ(nonresident[0].name, "Windows file expansion library");  // the description
    CB_CHECK_EQ(nonresident[1].name, "LZREAD");
    CB_CHECK_EQ(nonresident[1].ordinal, 5);
    const std::vector<std::string> refs = {"KERNEL", "USER"};
    CB_CHECK(m.module_refs() == refs);
});

CB_TEST("formats.ne.segments_relocations_entries", [] {
    auto m = ne::Module::open(testdata("lzexpand.dll"));
    const auto segs = m.segments();
    CB_CHECK_EQ(segs.size(), std::size_t{12});
    CB_CHECK_EQ(segs[0].index, 1);
    CB_CHECK_EQ(segs[0].file_offset, std::uint64_t{768});
    CB_CHECK_EQ(segs[0].length, 456u);
    CB_CHECK_EQ(segs[0].flags, 0x1D50);
    CB_CHECK(!segs[0].is_data());
    CB_CHECK_EQ(segs[11].file_offset, std::uint64_t{1312});  // the last segment is stored early (a data segment)
    CB_CHECK(segs[11].is_data());
    const std::size_t expected_relocs[] = {6, 17, 0, 5, 0, 2, 12, 4, 3, 6, 6, 0};
    std::size_t imports_by_ordinal = 0, internals = 0;
    for (std::size_t i = 0; i < segs.size(); ++i) {
        const auto relocs = m.relocations(segs[i]);
        CB_CHECK_EQ(relocs.size(), expected_relocs[i]);
        for (const auto& r : relocs) {
            if (const auto* imp = std::get_if<ne::ImportOrdinalRef>(&r.target)) {
                ++imports_by_ordinal;
                CB_CHECK(imp->module == 1 || imp->module == 2);  // KERNEL or USER
            } else if (std::holds_alternative<ne::InternalRef>(r.target)) {
                ++internals;
            }
        }
    }
    CB_CHECK(imports_by_ordinal > 0);
    CB_CHECK(internals > 0);
    // the places those records point into the module from: each far call, at its offset word, with where it goes
    const auto goes = [&](std::size_t segment, std::uint32_t site, std::uint32_t to, std::uint32_t offset) {
        for (const ne::InternalPlace& p : m.internal_places(segs[segment - 1]))
            if (p.site == site) return p.segment == to && p.offset == offset;
        return false;
    };
    CB_CHECK(goes(2, 0x0019, 8, 0x00AA));
    CB_CHECK(goes(2, 0x004A, 8, 0x01A2));
    CB_CHECK(goes(2, 0x0174, 5, 0x0052));
    CB_CHECK(goes(4, 0x004B, 1, 0x0000));
    CB_CHECK(m.internal_places(segs[2]).empty());
    const auto entries = m.entries();
    CB_CHECK_EQ(entries.size(), std::size_t{30});
    CB_CHECK(entries[0].kind == ne::Entry::Kind::Moveable);
    CB_CHECK_EQ(entries[0].ordinal, 1u);
    CB_CHECK_EQ(entries[0].segment, 4);
    CB_CHECK_EQ(entries[0].offset, 0x15C);
    CB_CHECK_EQ(entries[12].ordinal, 13u);
    CB_CHECK_EQ(m.export_ordinals().size(), std::size_t{30});
});

CB_TEST("formats.ne.resources", [] {
    auto m = ne::Module::open(testdata("charmap.exe"));
    const auto res = m.resources();
    CB_CHECK_EQ(res.size(), std::size_t{8});
    CB_CHECK_EQ(res[0].type, "GROUP_ICON");
    CB_CHECK_EQ(res[0].id, "#111");
    CB_CHECK_EQ(res[0].id_number.value(), 111);
    CB_CHECK_EQ(res[0].type_number.value(), 14);
    CB_CHECK_EQ(res[0].file_offset, std::uint64_t{11680});
    CB_CHECK_EQ(res[0].length, std::uint64_t{48});
    CB_CHECK_EQ(res[2].type, "DIALOG");
    CB_CHECK_EQ(res[2].id, "CHARMAP");  // a named resource: the table's own string
    CB_CHECK(!res[2].id_number.has_value());
    CB_CHECK_EQ(res[7].type, "ICON");
    CB_CHECK_EQ(res[7].id, "#2");
    CB_CHECK_EQ(res[5].type, "VERSION");
});

CB_TEST("formats.ne.standalone_image_reads_back_the_same", [] {
    const Bytes original = testdata("charmap.exe");
    auto m = ne::Module::open(original);
    CB_CHECK_EQ(m.tables_end(), std::uint64_t{438});
    auto again = ne::Module::open(m.standalone());
    CB_CHECK_EQ(again.module_name(), m.module_name());
    CB_CHECK(names_of(again.nonresident_names()) == names_of(m.nonresident_names()));
    CB_CHECK_EQ(again.entries().size(), m.entries().size());
    const auto a = m.segments();
    const auto b = again.segments();
    CB_CHECK_EQ(a.size(), b.size());
    for (std::size_t i = 0; i < a.size(); ++i) {
        CB_CHECK_EQ(a[i].length, b[i].length);
        if (!a[i].file_offset) continue;
        const std::size_t n = a[i].length;
        CB_CHECK(std::equal(m.data().begin() + static_cast<std::ptrdiff_t>(a[i].file_offset), m.data().begin() + static_cast<std::ptrdiff_t>(a[i].file_offset + n),
                            again.data().begin() + static_cast<std::ptrdiff_t>(b[i].file_offset)));
        CB_CHECK_EQ(m.relocations(a[i]).size(), again.relocations(b[i]).size());
    }
    const auto ra = m.resources();
    const auto rb = again.resources();
    CB_CHECK_EQ(ra.size(), rb.size());
    for (std::size_t i = 0; i < ra.size(); ++i) {
        CB_CHECK_EQ(ra[i].type + ra[i].id, rb[i].type + rb[i].id);
        CB_CHECK_EQ(ra[i].length, rb[i].length);
    }
});

CB_TEST("formats.ne.embedded_modules_and_boot_images", [] {
    const Bytes data = testdata("lzexpand.dll");
    const auto found = ne::embedded(data);
    CB_CHECK_EQ(found.size(), std::size_t{1});
    CB_CHECK_EQ(found[0].first, std::uint64_t{128});
    CB_CHECK_EQ(found[0].second, "LZEXPAND");
    // a boot image's resident file with an empty overlay: the same module, with its offsets pointing into resident+overlay
    const auto modules = ne::open_boot_image(data, Bytes());
    CB_CHECK_EQ(modules.size(), std::size_t{1});
    CB_CHECK_EQ(modules[0].first, "LZEXPAND");
    CB_CHECK_EQ(modules[0].second.overlay_at().value(), std::uint64_t{data.size()});
    CB_CHECK_EQ(modules[0].second.module_name(), "LZEXPAND");
    // preloaded segments are where they are in the plain module
    const auto plain = ne::Module::open(data).segments();
    const auto boot = modules[0].second.segments();
    for (std::size_t i = 0; i < plain.size(); ++i)
        if (plain[i].flags & ne::kPreload) CB_CHECK_EQ(boot[i].file_offset, plain[i].file_offset);
    CB_CHECK(ne::embedded(testdata("lz32.dll")).empty());  // a PE has no NE module inside
});

namespace {

// The header of a small module at the writer's end: `segments` entries (offset in paragraphs, length, flags, minimum allocation), no
// resources, no imports, an empty entry table; `next` the paragraph of the next header (a boot image's CRC field), `nonresident` where its
// non-resident names are, in paragraphs. Each header is 0x40 bytes and its tables follow it.
void put_header(io::ByteWriter& out, std::string_view name, std::uint16_t flags, std::uint16_t next, std::uint32_t nonresident, std::uint16_t nonresident_size,
                const std::vector<std::array<std::uint16_t, 4>>& segments) {
    const std::size_t at = out.size();
    const auto nseg = static_cast<std::uint16_t>(segments.size());
    const std::uint16_t segtab = 0x40, resn = static_cast<std::uint16_t>(segtab + 8 * nseg);
    const auto modref = static_cast<std::uint16_t>(resn + 1 + name.size() + 2 + 1), imptab = modref, entoff = static_cast<std::uint16_t>(imptab + 1);
    out.bytes(as_bytes("NE"));
    out.u8(5), out.u8(0), out.u16(entoff), out.u16(1), out.u32(next), out.u16(flags), out.u16(0), out.u16(0), out.u16(0);
    out.u32(0), out.u32(0), out.u16(nseg), out.u16(0), out.u16(nonresident_size);
    out.u16(segtab), out.u16(resn), out.u16(resn), out.u16(modref), out.u16(imptab), out.u32(nonresident), out.u16(0), out.u16(4), out.u16(0);
    out.zeros(at + 0x40 - out.size());
    for (const auto& s : segments)
        for (const std::uint16_t v : s) out.u16(v);
    out.u8(static_cast<std::uint8_t>(name.size())), out.bytes(as_bytes(name)), out.u16(0), out.u8(0);   // resident names
    out.u8(0);                                                                                             // imported names
    out.u8(0);                                                                                             // entry table
}

}  // namespace

// A Windows 1.x boot image as Setup writes it (the layout read from WIN100.BIN and WIN100.OVL): the MZ header's e_lfanew finds the first
// module, each header's CRC field the next one's paragraph. A segment loaded at start is in the resident file, one loaded on demand in the
// overlay, each at its paragraph there; the non-resident names are in the overlay. A preloaded discardable segment's length holds its
// minimum allocation (the data padded to it) and its minimum allocation the paragraph of its copy in the overlay; any other keeps its own.
CB_TEST("formats.ne.a_boot_image_chain_finds_every_module_and_each_stands_alone", [] {
    io::ByteWriter resident;
    resident.zeros(0x40);
    resident.patch_u16(0, 0x5A4D);
    resident.patch_u32(0x3C, 0x40);
    put_header(resident, "MOUSE", 0x8005, 0x10, 0x3, 9, {{0x2, 4, 0x0000, 0x0999}});   // its code on demand: in the overlay at 0x20
    resident.zeros(0x100 - resident.size());
    put_header(resident, "FONTS", 0x8004, 0, 0x4, 9, {});   // no segments: a font module, which a scan for headers passes over
    // the overlay: MOUSE's code at 0x20, the descriptions (non-resident name 0) at 0x30 and 0x40
    io::ByteWriter overlay;
    overlay.zeros(0x20);
    overlay.bytes(Bytes{0xCB, 0x90, 0x90, 0x90});
    overlay.zeros(0x30 - overlay.size());
    overlay.bytes(as_bytes("\x05" "mouse")), overlay.u16(0), overlay.u8(0);
    overlay.zeros(0x40 - overlay.size());
    overlay.bytes(as_bytes("\x05" "fonts")), overlay.u16(0), overlay.u8(0);
    const Bytes bin = resident.take(), ovl = overlay.take();

    const auto chain = ne::boot_image_chain(bin);
    CB_CHECK_EQ(chain.size(), std::size_t{2});
    CB_CHECK_EQ(chain[0].first, std::uint64_t{0x40});
    CB_CHECK_EQ(chain[0].second, "MOUSE");
    CB_CHECK_EQ(chain[1].first, std::uint64_t{0x100});
    CB_CHECK_EQ(chain[1].second, "FONTS");
    CB_CHECK_EQ(ne::embedded(bin).size(), std::size_t{1});   // (the scan alone misses FONTS)

    const auto modules = ne::open_boot_image(bin, ovl);
    CB_CHECK_EQ(modules.size(), std::size_t{2});
    CB_CHECK_EQ(ne::boot_module_file_name(modules[0].second), "MOUSE.DRV");
    CB_CHECK_EQ(ne::boot_module_file_name(modules[1].second), "FONTS.FON");
    CB_CHECK_EQ(modules[0].second.nonresident_names().at(0).name, "mouse");

    // standing alone: the code from the overlay, its own minimum allocation (a segment loaded on demand keeps it), no link to a next header
    const ne::Module alone = ne::Module::open(modules[0].second.standalone());
    const auto segs = alone.segments();
    CB_CHECK_EQ(segs.size(), std::size_t{1});
    CB_CHECK_EQ(segs[0].length, std::uint32_t{4});
    CB_CHECK_EQ(segs[0].min_alloc, std::uint32_t{0x999});
    CB_CHECK_EQ(alone.data()[segs[0].file_offset], std::uint8_t{0xCB});
    CB_CHECK_EQ(alone.header().crc, std::uint32_t{0});
    CB_CHECK_EQ(alone.nonresident_names().at(0).name, "mouse");
    CB_CHECK_EQ(ne::Module::open(modules[1].second.standalone()).module_name(), "FONTS");

    CB_CHECK(ne::boot_image_chain(testdata("lz32.dll")).empty());   // a PE: its e_lfanew finds no NE header

    // made again from the modules standing alone (fuse_boot_image): the same chain and code, the stub's size the new file's, and the
    // record after the last module kept
    io::ByteWriter with_tail;
    with_tail.bytes(bin);
    with_tail.zeros(0x180 - with_tail.size());
    with_tail.bytes(Bytes{0x00, 0x00, 0xFF, 0xFF});
    Bytes bin2 = with_tail.take();
    bin2[0x108] = 0x18;   // (FONTS links to it)
    const ne::BootImage again = ne::fuse_boot_image(bin2, ovl, {modules[0].second.standalone(), modules[1].second.standalone()});
    const auto chain2 = ne::boot_image_chain(again.resident);
    CB_CHECK_EQ(chain2.size(), std::size_t{2});
    CB_CHECK_EQ(chain2[1].second, "FONTS");
    const auto modules2 = ne::open_boot_image(again.resident, again.overlay);
    const auto segs2 = modules2.at(0).second.segments();
    CB_CHECK_EQ(segs2.at(0).min_alloc, std::uint32_t{0x999});
    CB_CHECK_EQ(modules2[0].second.data()[segs2[0].file_offset], std::uint8_t{0xCB});
    CB_CHECK(segs2[0].file_offset >= again.resident.size());   // (loaded on demand: in the overlay)
    CB_CHECK_EQ(modules2[0].second.nonresident_names().at(0).name, "mouse");
    CB_CHECK_EQ(modules2[1].second.nonresident_names().at(0).name, "fonts");
    CB_CHECK_EQ(std::uint32_t{again.resident[2]} | std::uint32_t{again.resident[3]} << 8, std::uint32_t(again.resident.size() % 512));
    const std::size_t tail = std::size_t{again.resident[chain2[1].first + 8]} << 4;
    CB_CHECK_EQ(again.resident.at(tail + 2), std::uint8_t{0xFF});
});

CB_TEST("formats.ne.flag_2000h_is_32_bit_code_only_from_windows_3_on", [] {
    ne::Header win1;   // Windows 1.01's CALC: linker 4.0, no expected version; its code segment's F130 is discard priority 15
    win1.linker_version = 4;
    win1.expected_windows_version = std::uint16_t{0};
    ne::Header win95;  // Windows 95's GDI: linker 5.60, made for Windows 4.0
    win95.linker_version = 5;
    win95.expected_windows_version = std::uint16_t{0x0400};
    const ne::Segment priority{.flags = 0xF130}, thunks{.flags = 0x2D50}, plain{.flags = 0x1D50}, data{.flags = 0x2D51};
    CB_CHECK(ne::before_windows3(win1) && !ne::before_windows3(win95));
    CB_CHECK(!ne::is_32bit_code(win1, priority));
    CB_CHECK(!ne::is_32bit_code(win1, thunks));
    CB_CHECK(ne::is_32bit_code(win95, thunks));
    CB_CHECK(!ne::is_32bit_code(win95, plain));
    CB_CHECK(!ne::is_32bit_code(win95, data));   // a data segment is never code
});

CB_TEST("formats.ne.errors", [] {
    CB_CHECK_THROWS_AS(FormatError, ne::Module::open(Bytes{1, 2, 3}));
    CB_CHECK_THROWS_AS(FormatError, ne::Module::open(testdata("lz32.dll")));  // a PE: no NE signature
    CB_CHECK(!ne::Module::try_open(testdata("lz32.dll")).has_value());
    CB_CHECK(ne::Module::try_open(testdata("lzexpand.dll")).has_value());
    const Bytes whole = testdata("lzexpand.dll");
    // the NE header cut short: a truncated read
    const Bytes cut(whole.begin(), whole.begin() + 128 + 0x20);
    CB_CHECK_THROWS_AS(TruncatedError, ne::Module::open(cut));
    // tables cut off: the reader that needs them fails, with a FormatError, rather than reading outside the data
    const Bytes tables_cut(whole.begin(), whole.begin() + 128 + 0x44);
    auto m = ne::Module::open(tables_cut);
    CB_CHECK(m.resident_names().empty());  // a name table that is not in the data lists nothing
    CB_CHECK_THROWS_AS(FormatError, m.segments());
    // a relocation count that is garbage (the segment's table is not where it says): no relocations rather than an error
    Bytes garbage = whole;
    auto good = ne::Module::open(whole);
    const auto seg = good.segments()[0];
    garbage[seg.file_offset + seg.length] = 0xFF, garbage[seg.file_offset + seg.length + 1] = 0xFF;
    CB_CHECK(ne::Module::open(garbage).relocations(seg).empty());
});

// Damaged copies of a real module: every reader either answers or throws a cb::Error (never crashes, never reads outside).
CB_TEST("formats.ne.damage_never_crashes", [] {
    const Bytes whole = testdata("charmap.exe");
    for (std::size_t at = 128; at < 128 + 0x40; ++at) {
        Bytes bad = whole;
        bad[at] = static_cast<std::uint8_t>(bad[at] ^ 0xFF);
        try {
            auto m = ne::Module::open(bad);
            for (const auto& s : m.segments()) (void)m.relocations(s);
            (void)m.entries();
            (void)m.resources();
            (void)m.module_refs();
            (void)m.resident_names();
            (void)m.nonresident_names();
            (void)m.tables_end();
            (void)m.standalone();
        } catch (const Error&) {  // a damaged header is allowed to be an error; only crashes and wild reads are not
        }
    }
});
