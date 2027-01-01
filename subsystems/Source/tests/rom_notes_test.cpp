// source/rom_notes: what a ROM's code works on, by name.
#include "source/rom_notes.hpp"

#include "core/testing.hpp"

namespace {

using namespace cb;
using source::rom_notes::Insn;
using source::rom_notes::RomNames;
using source::rom_notes::RomNotes;

Insn insn(std::size_t size, std::string mnemonic, std::string operands, std::optional<std::uint32_t> target = std::nullopt) {
    return {Bytes(size, 0x90), std::move(mnemonic), std::move(operands), target};
}

RomNames names() {
    RomNames n;
    n.ports = {{0x20, "PIC1_COMMAND"}, {0x3F4, "FDC_STATUS"}};
    n.cmos = {{0x0F, "shutdown_status"}};
    n.variables = {{0x13, {"memory_size_kb", 2}}, {0x1E, {"kbd_buffer", 32}}};
    return n;
}

CB_TEST("source.rom_notes.a_segment_loaded_from_the_rom_names_the_variables", [] {
    Bytes rom(0x400, 0);
    rom[0x200] = 0x40;   // the word at cs:[200h]
    const std::map<std::uint32_t, Insn> code = {{0x300, insn(5, "mov", "ds, word ptr cs:[0x200]")},
                                                {0x305, insn(3, "mov", "ax, word ptr [0x13]")},
                                                {0x308, insn(3, "call", "0x320", 0x320)},
                                                {0x30B, insn(1, "pop", "ds")},
                                                {0x30C, insn(3, "mov", "ax, word ptr [0x13]")},
                                                {0x30F, insn(1, "ret", "")},
                                                {0x320, insn(3, "mov", "al, byte ptr [0x20]")},
                                                {0x323, insn(1, "ret", "")}};
    const RomNames known = names();
    const RomNotes notes(code, {0x300}, {0x300, 0x320}, rom, known, false);
    CB_CHECK_EQ(notes.text(0x300, "mov    ds, word ptr cs:[0200h]"), "mov    ds, word ptr cs:[segment_0040_bios_data]");
    CB_CHECK_EQ(notes.text(0x305, "mov    ax, word ptr ds:[013h]"), "mov    ax, word ptr ds:[memory_size_kb]");
    CB_CHECK_EQ(notes.text(0x320, "mov    al, byte ptr ds:[020h]"), "mov    al, byte ptr ds:[kbd_buffer + 2]");   // its only caller's DS
    CB_CHECK_EQ(notes.text(0x30C, "mov    ax, word ptr ds:[013h]"), "mov    ax, word ptr ds:[013h]");              // DS is another by now
});

CB_TEST("source.rom_notes.ports", [] {
    const std::map<std::uint32_t, Insn> code = {{0x300, insn(3, "mov", "dx, 0x3f2")},
                                                {0x303, insn(3, "add", "dx, 2")},
                                                {0x306, insn(1, "in", "al, dx")},
                                                {0x307, insn(2, "out", "0x20, al")},
                                                {0x309, insn(1, "ret", "")}};
    const RomNames known = names();
    const RomNotes notes(code, {0x300}, {0x300}, Bytes(0x400, 0), known, false);
    CB_CHECK_EQ(notes.comment(0x306), "FDC_STATUS");
    CB_CHECK_EQ(notes.text(0x307, "out    020h, al"), "out    port_PIC1_COMMAND, al");
});

CB_TEST("source.rom_notes.two_ways_to_a_place_keep_what_they_agree_on", [] {
    const std::map<std::uint32_t, Insn> code = {{0x300, insn(3, "mov", "ax, 0x40")}, {0x303, insn(2, "mov", "ds, ax")},
                                                {0x305, insn(2, "je", "0x309", 0x309)}, {0x307, insn(2, "mov", "ds, bx")},
                                                {0x309, insn(3, "mov", "ax, word ptr [0x13]")}, {0x30C, insn(1, "ret", "")}};
    const RomNames known = names();
    const RomNotes notes(code, {0x300}, {0x300}, Bytes(0x400, 0), known, false);
    CB_CHECK_EQ(notes.text(0x309, "mov    ax, word ptr ds:[013h]"), "mov    ax, word ptr ds:[013h]");
});

CB_TEST("source.rom_notes.a_routine_known_by_its_bytes", [] {
    std::map<std::uint32_t, Insn> code = {{0x300, insn(2, "mov", "al, 0xf")}, {0x302, insn(3, "call", "0x310", 0x310)}, {0x305, insn(1, "ret", "")},
                                          {0x310, insn(2, "out", "0x70, al")}, {0x312, insn(3, "call", "0x300", 0x300)}, {0x315, insn(1, "ret", "")}};
    RomNames known = names();
    code.at(0x300).bytes[0] = 0xB0;
    const auto digests = source::rom_notes::routine_digests(code, 0x310, 0x40);
    CB_CHECK_EQ(digests.size(), 3u);
    source::rom_notes::Routine read;
    read.name = "read_cmos", read.size = digests.back().first, read.al = "cmos";
    read.labels[2] = "chosen";
    known.routines.emplace(digests.back().second, read);
    code.at(0x312).bytes[2] = 0x55;   // another build calls another place: the same routine
    const RomNotes notes(code, {0x300}, {0x300, 0x310}, Bytes(0x400, 0), known, false);
    CB_CHECK_EQ(notes.names().at(0x310), "read_cmos");
    CB_CHECK_EQ(notes.names().at(0x312), "chosen");
    CB_CHECK_EQ(notes.comment(0x302), "CMOS shutdown_status");
});

CB_TEST("source.rom_notes.what_only_passes_on_is_known_by_where_it_goes", [] {
    // two of `call x / retf`, the same bytes but for the distance, and the two routines they call
    const std::map<std::uint32_t, Insn> code = {{0x300, insn(3, "call", "0x310", 0x310)}, {0x303, insn(1, "retf", "")},
                                                {0x304, insn(3, "call", "0x320", 0x320)}, {0x307, insn(1, "retf", "")},
                                                {0x310, insn(2, "nop", "")}, {0x312, insn(1, "ret", "")},
                                                {0x320, insn(4, "nop", "")}, {0x324, insn(1, "ret", "")}};
    RomNames known = names();
    const auto add = [&](std::uint32_t at, std::uint32_t size, std::string name, std::string calls) {
        source::rom_notes::Routine r;
        r.name = std::move(name), r.size = size, r.calls = std::move(calls);
        known.routines.emplace(source::rom_notes::routine_digests(code, at, size).back().second, r);
    };
    add(0x310, 3, "one", ""), add(0x320, 5, "two", ""), add(0x300, 4, "one_far", "one"), add(0x304, 4, "two_far", "two");
    const RomNotes notes(code, {0x300, 0x304}, {0x300, 0x304, 0x310, 0x320}, Bytes(0x400, 0), known, false);
    CB_CHECK_EQ(notes.names().at(0x300), "one_far");
    CB_CHECK_EQ(notes.names().at(0x304), "two_far");
});

CB_TEST("source.rom_notes.a_text_that_is_shown_and_a_setting_that_is_read", [] {
    const std::map<std::uint32_t, Insn> code = {{0x300, insn(1, "push", "cs")}, {0x301, insn(3, "push", "0x200")}, {0x304, insn(1, "push", "cs")},
                                                {0x305, insn(3, "call", "0x310", 0x310)}, {0x308, insn(3, "mov", "bx, 0xf0a")},
                                                {0x30B, insn(3, "call", "0x314", 0x314)}, {0x30E, insn(1, "ret", "")},
                                                {0x310, insn(2, "nop", "")}, {0x312, insn(1, "retf", "")},
                                                {0x314, insn(4, "nop", "")}, {0x318, insn(1, "ret", "")}};
    Bytes rom(0x400, 0);
    rom[0x200] = 'H', rom[0x201] = 'i';
    RomNames known = names();
    source::rom_notes::Routine shows, reads;
    shows.name = "show", shows.size = 3, shows.text = "stack";
    reads.name = "read", reads.size = 5, reads.bx = "setting";
    known.routines.emplace(source::rom_notes::routine_digests(code, 0x310, 3).back().second, shows);
    known.routines.emplace(source::rom_notes::routine_digests(code, 0x314, 5).back().second, reads);
    const RomNotes notes(code, {0x300}, {0x300, 0x310, 0x314}, rom, known, false);
    CB_CHECK_EQ(notes.text(0x301, "push   0200h"), "push   offset text_0200");
    CB_CHECK_EQ(notes.comment(0x301), "\"Hi\"");
    CB_CHECK(notes.texts().contains(0x200));
    CB_CHECK_EQ(notes.comment(0x30B), "CMOS shutdown_status, bits 2-3");
});

CB_TEST("source.rom_notes.a_rom_with_segments_of_its_own", [] {
    source::rom_notes::KnownRom rom;
    rom.segments = {0, 0x2BDC, 0xB500};
    CB_CHECK_EQ(rom.segment_of(0x2BDB), 0u);
    CB_CHECK_EQ(rom.segment_of(0x2BDC), 0x2BDCu);
    CB_CHECK_EQ(rom.segment_of(0xFFFF), 0xB500u);
    CB_CHECK_EQ(source::rom_notes::less_base(0), "");
    CB_CHECK_EQ(source::rom_notes::less_base(0x2BDC), " - 02BDCh");
    CB_CHECK_EQ(source::rom_notes::less_base(0xB500), " + 04B00h");   // (the assembler takes no displacement above 32K)
});

CB_TEST("source.rom_notes.the_known_roms_are_read", [] {
    const RomNames& all = RomNames::standard();
    CB_CHECK_EQ(all.roms.size(), 4u);
    for (const auto& [digest, rom] : all.roms) {
        CB_CHECK(!rom.places.empty() && !rom.about.empty() && !rom.starts.empty());
        for (const auto& [at, said] : rom.about) CB_CHECK(rom.places.contains(at) && !said.empty());
    }
});


}  // namespace
