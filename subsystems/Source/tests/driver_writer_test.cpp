// cb-unity: alone
// Tests of the driver writer over real Windows 95 drivers: BIOS, SPLITTER and SRAMMTD (formats/testdata), and DRVSPACE.BIN, a real-mode driver
// with a VxD (DSVXD) behind it (testdata/writers). The source the writer makes is held to the recorded `driver-source` output (run on the
// same files): byte for byte for the text with every instruction as a mnemonic (testdata/writers/driver_*.all.golden.asm, made by
// Writer.source(None)), and, with CodeBreaker's own assembler and linker, for the source after the rounds (driver_*.final.golden.asm), the driver it
// builds (it must be the original's module, and the recorded image is kept as driver_srammtd.built.vxd) and the VxD file DRVSPACE.BIN
// is put together from.
//
// Design notes:
//   * a patched field that runs past the end of its object (its first byte within three of the end) is not read as a marker in the decoder's
//     window;
//   * `Result::same()` is the module coming back (all five checks), not a share of bytes equal outside the patched
//     places;
//   * the service names come from the caller (ServiceLabel), not from a table the module reads itself;
//   * errors are the types of core/error.hpp; the files are written as Latin-1 with CRLF.

#include "source/driver_writer.hpp"

#include <algorithm>
#include <chrono>
#include <format>
#include <iostream>

#include <nlohmann/json.hpp>

#include "base/config.hpp"
#include "base/tree_config.hpp"
#include "core/arena.hpp"
#include "core/error.hpp"
#include "core/env.hpp"
#include "core/fs.hpp"
#include "core/json.hpp"
#include "core/testing.hpp"
#include "core/text.hpp"
#include "knowledge/package.hpp"
#include "symbols/driver_services.hpp"

namespace cb::source::driver_writer {
namespace {

using nlohmann::ordered_json;

std::filesystem::path drw_driver(std::string_view name) { return testing::data_path("formats/testdata/" + std::string(name)); }
std::filesystem::path drw_data(std::string_view name) { return testing::data_path("source/testdata/writers/" + std::string(name)); }

std::string drw_lf(const std::filesystem::path& file) { return text::replace_all(fs::read_text(file), "\r\n", "\n"); }

// The driver kit's names of the services.
const symbols::driver_services::Table& drw_table() {
    static const symbols::driver_services::Table table = [] {
        const knowledge::Value doc = knowledge::Value::from_json_text(fs::read_text(testing::data_path("symbols/testdata/driver_services.json")));
        const auto rows = [&](const char* kind) { return knowledge::Rows(*doc.get(kind)->map()); };
        return symbols::driver_services::Table::from_rows(rows("devices"), rows("services"), rows("drivers"), rows("messages"));
    }();
    return table;
}
// The driver of an LE file without the DOS program before it, whose words are the linker's own.
std::string drw_behind_the_stub(const std::filesystem::path& file) {
    const Bytes all = fs::read_file(file);
    constexpr std::size_t kWhere = 0x3C;
    std::size_t at = 0;
    for (std::size_t i = 4; i-- > 0;) at = at << 8 | all.at(kWhere + i);
    return at < all.size() ? std::string(as_text(ByteView(all).subspan(at))) : std::string();
}
ServiceLabel drw_label() {
    return [](std::uint32_t device, std::uint32_t service) { return drw_table().label(device, service); };
}

// Our own tools, and a file for what is probed that lives as long as the tests.
Options drw_options() {
    static const fs::ScopedTempDir probes_dir("cb_driver_writer_probes");
    return options_for(probes_dir.path() / "assembly_probes.json", drw_label());
}

// The first driver of a file, read and decoded, with the writer over it.
struct DrwWritten {
    std::vector<std::pair<std::string, formats::le::Module>> members;
    platforms::DecoderSet decoders;
    std::unique_ptr<Writer> writer;
    explicit DrwWritten(const std::filesystem::path& file) : members(formats::le::open_modules(file)) {
        writer = std::make_unique<Writer>(members.front().second, decoders.get(platforms::Arch::X86, 32, true), drw_label());
    }
};

void drw_check_all_mnemonics(const std::filesystem::path& file, std::string_view golden, std::size_t instructions, std::size_t raw_free_data, std::size_t functions) {
    DrwWritten d(file);
    const Writer::Text written = d.writer->source(nullptr);
    CB_CHECK_EQ(written.counts.instructions, instructions);
    CB_CHECK_EQ(written.counts.data, raw_free_data);
    CB_CHECK_EQ(d.writer->function_starts().size(), functions);
    CB_CHECK_EQ(d.writer->instruction_count(), instructions);
    CB_CHECK(written.text == text::replace_all(testing::regold_golden(drw_data(golden), written.text), "\r\n", "\n"));
}

CB_TEST("source.driver_writer.the_source_with_every_instruction_a_mnemonic_is_the_recorded_source", [] {
    drw_check_all_mnemonics(drw_driver("splitter.vxd"), "driver_splitter.all.golden.asm", 499, 97, 12);
    drw_check_all_mnemonics(drw_driver("srammtd.vxd"), "driver_srammtd.all.golden.asm", 415, 341, 6);
    // the VxD behind DRVSPACE.BIN: the loader reads the LE past the real-mode driver
    drw_check_all_mnemonics(drw_data("drvspace.bin"), "driver_dsvxd.all.golden.asm", 241, 100, 4);
});

CB_TEST("source.driver_writer.a_larger_driver_has_the_instructions_and_functions", [] {
    DrwWritten d(drw_driver("bios.vxd"));
    const Writer::Text written = d.writer->source(nullptr);
    CB_CHECK_EQ(written.counts.instructions, 4943u);
    CB_CHECK_EQ(written.counts.data, 1278u);
    CB_CHECK_EQ(d.writer->function_starts().size(), 156u);
    CB_CHECK_EQ(written.line_of.size(), 4828u);   // (every instruction that has a text; the line says which one it is)
    for (const auto& [line, at] : written.line_of) {
        const auto& ob = d.writer->objects().at(at.object);
        CB_CHECK(ob.ins.contains(at.offset));
        CB_CHECK(line >= 12);   // (behind the head)
    }
});

CB_TEST("source.driver_writer.a_place_that_nothing_can_be_written_at_is_the_nearest_place_before_it_and_the_distance", [] {
    DrwWritten d(drw_driver("splitter.vxd"));   // one object of 1540 bytes
    Writer& w = *d.writer;
    CB_CHECK_EQ(w.label(1, 0), "L1_00000");
    CB_CHECK_EQ(w.label(1, 3), "L1_00003");
    CB_CHECK_EQ(w.label(1, -5), "L1_00000 - 5");
    CB_CHECK_EQ(w.label(1, 0x7FFFFFFF), "L1_00604 + 2147482107");
    CB_CHECK_EQ(w.label(1, 0x80000010), "L1_00000 - 2147483632");   // (a 32-bit address past the middle of the range is negative)
    CB_CHECK_EQ(w.label(1, 0xFFFFFFF0), "L1_00000 - 16");
    // what the image names keeps its name: the control procedure, and the services under the names the kit gives them
    CB_CHECK_EQ(w.label(1, 153), "Splitter_control");
    CB_CHECK_EQ(w.label(1, 315), "Splitter_Service_0000");
});

CB_TEST("source.driver_writer.the_whole_driver_is_one_l2_tree_each_function_a_fragment_at_its_place", [] {
    DrwWritten d(drw_driver("splitter.vxd"));
    const Writer::Text written = d.writer->source(nullptr);
    CB_CHECK(d.writer->assembly().has_value());
    Arena arena;
    const ordered_json doc = translate::l2::to_json(*d.writer->assembly()->document(arena));
    std::size_t functions = 0;
    bool control = false;
    for (const ordered_json& unit : doc.at("units")) {
        if (unit.value("reason", "") != "function") continue;
        ++functions;
        if (unit.at("name") == "Splitter_control") {
            control = true;
            CB_CHECK(unit.at("origin").at("segment").get<int>() >= 1 && unit.at("length").get<int>() > 0);
        }
    }
    CB_CHECK_EQ(functions, 12u);
    CB_CHECK(control);
    CB_CHECK(written.text.starts_with("; Splitter -- a virtual device driver, reconstructed from the image by CodeBreaker.\n"));
});

// A call that was not found as code (it lies in the data) and leads to another object, as EE16's: the loader writes the distance, so the source
// has to say `call`; a `dd` of a distance between two segments is refused by MASM.
CB_TEST("source.driver_writer.a_call_in_the_data_to_another_object_is_written_as_a_call", [] {
    Bytes file = fs::read_file(drw_driver("bios.vxd"));
    // BIOS's record of the address of 2:2831 at 1:000C (kind, flags, place in the page, object, place meant) becomes that of a distance at
    // 1:0012, with the byte of a call before it, among zeros that nothing refers to
    const Bytes record{0x0C, 0x00, 0x02, 0x31, 0x28};
    const auto found = std::search(file.begin(), file.end(), record.begin(), record.end());
    CB_CHECK(found != file.end() && *(found - 2) == 7);
    *(found - 2) = 8;
    *found = 0x12;
    file.at(static_cast<std::size_t>(*formats::le::Module::from_buffer(file).file_offset(1, 0x11))) = 0xE8;
    const fs::ScopedTempDir folder("cb_driver_writer_call");
    fs::write_file(folder.path() / "call.vxd", file);
    const std::string text = DrwWritten(folder.path() / "call.vxd").writer->source(nullptr).text;
    CB_CHECK(text.find("        call L2_02831\n        db   03Dh") != std::string::npos);
    CB_CHECK(text.find("L2_02831 - ($ + 4)") == std::string::npos);
    // ...and after a byte that is no call's (VMM's `cmp eax, distance`), a jump with that byte put back
    file.at(static_cast<std::size_t>(*formats::le::Module::from_buffer(file).file_offset(1, 0x11))) = 0x3D;
    fs::write_file(folder.path() / "cmp.vxd", file);
    const std::string other = DrwWritten(folder.path() / "cmp.vxd").writer->source(nullptr).text;
    CB_CHECK(other.find("        org  $ - 1\n        jmp  near ptr L2_02831\n        org  $ - 5\n        db   03Dh\n        org  $ + 4\n") != std::string::npos);
});

// The address of a place in a 16-bit segment is `offset flat:`, of all four bytes: `offset` alone makes two of it (IFSMGR), the place alone a far address.
CB_TEST("source.driver_writer.an_address_in_a_16_bit_segment_is_written_in_full", [] {
    Bytes file = fs::read_file(drw_driver("bios.vxd"));
    const auto number = [&](std::size_t at) { return file[at] | file[at + 1] << 8 | file[at + 2] << 16 | file[at + 3] << 24; };
    const std::size_t le = static_cast<std::size_t>(number(0x3C)), second = le + static_cast<std::size_t>(number(le + 0x40)) + 24;
    file.at(second + 9) &= static_cast<std::uint8_t>(~0x20);   // the second object's flags: not 32-bit
    const fs::ScopedTempDir folder("cb_driver_writer_16");
    fs::write_file(folder.path() / "call.vxd", file);
    const std::string text = DrwWritten(folder.path() / "call.vxd").writer->source(nullptr).text;
    CB_CHECK(text.find("L1_00000:\n        dd   offset flat:BIOS_Service_0000\n        dd   offset flat:BIOS_Service_0001\n") != std::string::npos);
});

// BIOS with other bytes where its second object begins (an entry of the driver, so they are decoded as code).
std::string drw_bios_that_begins_with(const Bytes& code) {
    Bytes file = fs::read_file(drw_driver("bios.vxd"));
    const formats::le::Module image = formats::le::Module::from_buffer(file);
    const auto at = static_cast<std::size_t>(*image.file_offset(2, 0));
    std::ranges::copy(code, file.begin() + static_cast<std::ptrdiff_t>(at));
    const fs::ScopedTempDir folder("cb_driver_writer_jump");
    fs::write_file(folder.path() / "jump.vxd", file);
    return DrwWritten(folder.path() / "jump.vxd").writer->source(nullptr).text;
}

// Text read as code has jumps behind a prefix ("er" and a space: gs: jb). `near ptr` makes them longer than they are, and all behind them moves.
CB_TEST("source.driver_writer.a_jump_behind_a_prefix_stays_its_bytes", [] {
    const std::string text = drw_bios_that_begins_with({0x65, 0x72, 0x02, 0x72, 0x01, 0x90, 0xC3});
    CB_CHECK(text.find("        db   065h, 072h, 002h") != std::string::npos);
    CB_CHECK(text.find("        jb     short ") != std::string::npos);
    CB_CHECK(text.find("        jb     near ptr ") == std::string::npos);
});

CB_TEST("source.driver_writer.a_jecxz_behind_a_prefix_stays_its_bytes", [] {
    const std::string text = drw_bios_that_begins_with({0x66, 0xE3, 0x05, 0xE3, 0x03, 0x67, 0xE3, 0x00, 0xC3});
    CB_CHECK(text.find("        db   066h, 0E3h, 005h") != std::string::npos);
    CB_CHECK(text.find("        jecxz  ") != std::string::npos);
    CB_CHECK(text.find("        jcxz   ") != std::string::npos);
});

// What MASM 6.13 and our own assembler take for one and the same: the index said, sizes, and bytes where it takes the other of two encodings.
CB_TEST("source.driver_writer.the_instructions_are_written_as_masm_takes_them_too", [] {
    const std::string first = drw_bios_that_begins_with({0x8B, 0x04, 0x0E, 0x8B, 0x04, 0x4E, 0xC3});
    CB_CHECK(first.find("        mov    eax, dword ptr [esi + ecx*1]\n        mov    eax, dword ptr [esi + ecx*2]\n") != std::string::npos);
    CB_CHECK(first.find(".model flat\n        assume fs:nothing, gs:nothing\n") != std::string::npos);
    CB_CHECK(first.find("S2 segment dword public flat 'O2CODE'") != std::string::npos);
    const std::string registers = drw_bios_that_begins_with({0x38, 0xC8, 0x87, 0xCA, 0xC3});
    CB_CHECK(registers.find("        db   038h, 0C8h") != std::string::npos && registers.find("        db   087h, 0CAh") != std::string::npos);
    const std::string numbers = drw_bios_that_begins_with({0xD5, 0x0A, 0xD4, 0x10, 0x66, 0x61, 0xC3});
    CB_CHECK(numbers.find("        aad\n        db   0D4h, 010h") != std::string::npos && numbers.find("        popaw\n") != std::string::npos);
    const std::string unknown = drw_bios_that_begins_with({0xD6, 0xF1, 0xCA, 0x00, 0x00});
    CB_CHECK(unknown.find("        db   0D6h") != std::string::npos && unknown.find("        db   0F1h") != std::string::npos);
    CB_CHECK(unknown.find("        db   0CAh, 000h, 000h") != std::string::npos);
    const std::string memory = drw_bios_that_begins_with({0x0F, 0x01, 0x10, 0x67, 0x8B, 0x07, 0xC3});
    CB_CHECK(memory.find("        lgdt   fword ptr [eax]\n        db   067h, 08Bh, 007h") != std::string::npos);
});

// An object that stays in memory (CDFS's fourth has the flag 200h) is one the linker is told of.
CB_TEST("source.driver_writer.a_resident_object_is_said_to_the_linker", [] {
    Bytes file = fs::read_file(drw_driver("bios.vxd"));
    const auto number = [&](std::size_t at) { return file[at] | file[at + 1] << 8 | file[at + 2] << 16 | file[at + 3] << 24; };
    const std::size_t le = static_cast<std::size_t>(number(0x3C)), second = le + static_cast<std::size_t>(number(le + 0x40)) + 24;
    file.at(second + 9) |= 0x02;
    const fs::ScopedTempDir folder("cb_driver_writer_resident");
    fs::write_file(folder.path() / "resident.vxd", file);
    const DrwWritten d(folder.path() / "resident.vxd");
    const auto classes = d.writer->classes();
    CB_CHECK(classes.at(0).second.find("resident") == std::string::npos);
    CB_CHECK(classes.at(1).second.find(" resident") != std::string::npos);
});

// LMOUSE's descriptor block is exported as _LMOUSE_DDB: the source's public name is the one the .def exports.
CB_TEST("source.driver_writer.the_descriptor_block_has_the_name_it_is_exported_under", [] {
    Bytes file = fs::read_file(drw_driver("bios.vxd"));
    const std::string_view name = "BIOS_DDB";
    const auto found = std::search(file.begin(), file.end(), name.begin(), name.end());
    CB_CHECK(found != file.end());
    *found = 'V';
    const fs::ScopedTempDir folder("cb_driver_writer_export");
    fs::write_file(folder.path() / "export.vxd", file);
    const std::string text = DrwWritten(folder.path() / "export.vxd").writer->source(nullptr).text;
    CB_CHECK(text.find("public VIOS_DDB\nVIOS_DDB:\n") != std::string::npos);
});

// SBAWE's second export: its entry stands behind the mark that ends the table, and the .def that names it did not link.
CB_TEST("source.driver_writer.an_export_behind_the_end_of_the_table_has_its_name", [] {
    const formats::le::Module image = formats::le::Module::from_buffer(fs::read_file(drw_driver("bios.vxd")));
    const formats::le::Place where = image.descriptor()->at_control.value();
    formats::le::Parts parts = image.parts();
    std::vector<formats::le::NameOrdinal> named = image.names().second;
    named.push_back({"_behind", 2});
    parts.nonresident = named;
    Bytes& table = parts.entry_table;   // (one entry and the mark)
    table.insert(table.end(), {1, 3, static_cast<std::uint8_t>(where.object), 0, 3, static_cast<std::uint8_t>(where.offset), static_cast<std::uint8_t>(where.offset >> 8), 0, 0, 0});
    const fs::ScopedTempDir folder("cb_driver_writer_behind");
    fs::write_file(folder.path() / "behind.vxd", formats::le::write_parts(parts));
    const std::string text = DrwWritten(folder.path() / "behind.vxd").writer->source(nullptr).text;
    CB_CHECK(text.find("public _behind\n_behind:\n") != std::string::npos);
    CB_CHECK_EQ(formats::le::Module::open(folder.path() / "behind.vxd").exports().size(), std::size_t{1});   // (Windows reads to the mark)
});

CB_TEST("source.driver_writer.a_service_call_is_the_int_and_its_two_words_with_the_service_named_beside", [] {
    DrwWritten d(drw_driver("bios.vxd"));
    const Writer::Text written = d.writer->source(nullptr);
    std::size_t calls = 0;
    for (const auto& [i, ob] : d.writer->objects()) calls += ob.services.size();
    CB_CHECK(calls > 20);
    CB_CHECK(written.text.find("        int  20h\n        dd   0") != std::string::npos);
});

CB_TEST("source.driver_writer.without_an_assembler_nothing_builds_and_the_note_says_so", [] {
    fs::ScopedTempDir dir("cb_driver_writer");
    Options none;   // no tools
    none.probes = dir.path() / "probes.json";
    const Result r = reconstruct(drw_driver("splitter.vxd"), dir.path() / "out", none);
    CB_CHECK(!r.linked && !r.same() && !r.image.has_value());
    CB_CHECK_EQ(r.notes.size(), 1u);
    CB_CHECK(r.notes.front().starts_with("assembler: "));
    CB_CHECK_EQ(r.instructions, 499u);
    CB_CHECK(std::filesystem::is_regular_file(dir.path() / "out" / "splitter.asm"));
    CB_CHECK(std::filesystem::is_regular_file(dir.path() / "out" / "module.l2.json"));
    // nothing was probed, so nothing is known to come back from its mnemonic: every instruction but the service calls is written as bytes
    // (those are 135 of the 499; they are neither one nor the other)
    CB_CHECK_EQ(r.raw, 364u);
});

CB_TEST("source.driver_writer.a_file_that_is_not_a_driver_and_a_member_it_has_not_got_are_errors", [] {
    fs::ScopedTempDir dir("cb_driver_writer");
    Options none;
    CB_CHECK_THROWS_AS(FormatError, (void)reconstruct(drw_driver("choice.com"), dir.path() / "a", none));
    CB_CHECK_THROWS_AS(UsageError, (void)reconstruct(drw_driver("splitter.vxd"), dir.path() / "b", none, 1));
    CB_CHECK_THROWS_AS(IoError, (void)reconstruct(dir.path() / "absent.vxd", dir.path() / "c", none));
});

CB_TEST("source.driver_writer.the_command_says_how_to_use_it_and_names_a_driver_that_is_not_there", [] {
    std::vector<std::string> said;
    const auto say = [&](std::string_view line) { said.emplace_back(line); };
    Environment env;
    CB_CHECK_EQ(command({}, env, say), 2);
    CB_CHECK(said.size() == 1 && said.front().starts_with("driver_writer -- a virtual device driver"));
    const std::vector<std::string> absent = {"no-such-driver.vxd"};
    CB_CHECK_THROWS_AS(NotFoundError, (void)command(absent, env, say));
    const std::vector<std::string> no_folder = {"--out"};
    CB_CHECK_THROWS_AS(UsageError, (void)command(no_folder, env, say));
});

// ---- with our assembler and linker ----------------------------------------------------------------------------

void drw_check_built(const Result& r, std::size_t instructions, std::size_t raw, std::size_t data) {
    CB_CHECK(r.linked);
    CB_CHECK(r.same());
    CB_CHECK(r.built.has_value() && r.built->same.has_value() && *r.built->same == 1.0);
    CB_CHECK_EQ(r.instructions, instructions);
    CB_CHECK_EQ(r.raw, raw);
    CB_CHECK_EQ(r.data, data);
    CB_CHECK_EQ(r.rounds, 1u);
    CB_CHECK(r.differing_objects.empty());
    CB_CHECK(r.definitions.has_value() && r.l2.has_value());
}

CB_TEST("source.driver_writer.a_driver_is_written_built_and_comes_back_the_original_module", [] {
    const auto options = drw_options();
    fs::ScopedTempDir dir("cb_driver_writer");
    const Result r = reconstruct(drw_driver("srammtd.vxd"), dir.path(), options);
    drw_check_built(r, 415, 4, 341);
    CB_CHECK(r.source == dir.path() / "srammtd.asm");
    // the source after the rounds is the recorded one, the four instructions it could not have back written as bytes
    CB_CHECK(drw_lf(r.source) == text::replace_all(testing::regold_golden(drw_data("driver_srammtd.final.golden.asm"), drw_lf(r.source)), "\r\n", "\n"));
    CB_CHECK(drw_behind_the_stub(*r.image) == drw_behind_the_stub(drw_data("driver_srammtd.built.vxd")));
    // the definitions the linker was given, and the L2 tree beside the source
    CB_CHECK(fs::read_text(*r.definitions).starts_with("; "));
    CB_CHECK(fs::read_text(dir.path() / "module.l2.json").find("\"reason\": \"function\"") != std::string::npos);
    // made again in the same folder: the .def is kept as it is
    const std::string def = fs::read_text(*r.definitions);
    const Result again = reconstruct(drw_driver("srammtd.vxd"), dir.path(), options);
    CB_CHECK(again.same() && fs::read_text(*again.definitions) == def);
});

CB_TEST("source.driver_writer.the_vxd_behind_a_real_mode_driver_is_written_as_the_hook_of_the_dos_writer", [] {
    const auto options = drw_options();
    fs::ScopedTempDir dir("cb_driver_writer");
    const Result direct = reconstruct(drw_data("drvspace.bin"), dir.path() / "direct", options);
    drw_check_built(direct, 241, 3, 100);
    CB_CHECK(direct.source == dir.path() / "direct" / "dsvxd.asm");
    CB_CHECK(drw_lf(direct.source) == text::replace_all(testing::regold_golden(drw_data("driver_dsvxd.final.golden.asm"), drw_lf(direct.source)), "\r\n", "\n"));
    CB_CHECK(drw_behind_the_stub(*direct.image) == drw_behind_the_stub(drw_data("dsvxd.vxd")));   // (the recorded image)

    // the hook: what dos_writer asks for, answered with the same
    std::vector<std::string> said;
    const dos_writer::WriteVxd hook = vxd_writer(options);
    const dos_writer::VxdPart part = hook(drw_data("drvspace.bin"), dir.path() / "hook", [&](const std::string& line) { said.push_back(line); });
    CB_CHECK(part.linked && part.same);
    CB_CHECK_EQ(part.instructions, 241u);
    CB_CHECK_EQ(part.raw, 3u);
    CB_CHECK_EQ(part.data, 100u);
    CB_CHECK_EQ(part.rounds, 1u);
    CB_CHECK(part.source == dir.path() / "hook" / "dsvxd.asm");
    CB_CHECK(part.image.has_value() && drw_behind_the_stub(*part.image) == drw_behind_the_stub(drw_data("dsvxd.vxd")));
    CB_CHECK(said.empty());   // (nothing came back different: no round to report)

    // and wired into the DOS writer, DRVSPACE.BIN is laid out as the original is
    dos_writer::Options dos = dos_writer::options_for(dir.path() / "dos_probes.json");
    dos.write_vxd = hook;
    const dos_writer::Result file = dos_writer::reconstruct(drw_data("drvspace.bin"), dir.path() / "file", dos);
    CB_CHECK_EQ(file.kind, "driver+vxd");
    CB_CHECK_EQ(file.parts.size(), 2u);
    CB_CHECK(file.parts[0].same && file.parts[1].name == "vxd" && file.parts[1].same);
    CB_CHECK_EQ(file.instructions, 7136u);
    CB_CHECK_EQ(file.raw, 66u);
    CB_CHECK_EQ(file.data, 38379u);
    CB_CHECK(!file.same && file.equivalent);
    CB_CHECK(file.file.has_value());
});

// The proof over the corpus, outside the suite's own inputs: CB_DRIVER_WRITER_FILES names drivers (separated by `;`), CB_DRIVER_WRITER_OUT the
// folder their sources are written under (<out>/<stem>), CB_DRIVER_WRITER_PROBES the file what was probed is kept in (else a new one for the run);
// a line a driver says how long it took. Nothing happens where it is not set.
CB_TEST("source.driver_writer.the_drivers_named_in_the_environment_come_back", [] {
    const std::optional<std::string> files = cb::testing::opt_in("CB_DRIVER_WRITER_FILES", "drivers to write (separated by ;)");
    const std::optional<std::string> out = cb::testing::opt_in("CB_DRIVER_WRITER_OUT", "the folder to write the driver sources under");
    auto options = drw_options();
    if (const auto probes = env::get("CB_DRIVER_WRITER_PROBES")) options.probes = fs::from_text(*probes);   // (a file that keeps what was probed: warm)
    for (const std::string_view file : text::split(*files, ';')) {
        const std::filesystem::path path = fs::from_text(file);
        const auto begun = std::chrono::steady_clock::now();
        const Result r = reconstruct(path, fs::from_text(*out) / path.stem(), options);
        const auto took = std::chrono::duration<double>(std::chrono::steady_clock::now() - begun).count();
        std::cout << std::format("{}: linked {} same {} instructions {} raw {} data {} rounds {} in {:.2f} s\n", fs::to_text(path.filename()), r.linked, r.same(), r.instructions,
                                 r.raw, r.data, r.rounds, took);
        CB_CHECK(r.linked && r.same());
    }
});

CB_TEST("source.driver_writer.the_command_writes_and_reports_a_driver", [] {
    const auto options = drw_options();
    fs::ScopedTempDir dir("cb_driver_writer");
    std::vector<std::string> said;
    const auto say = [&](std::string_view line) { said.emplace_back(line); };
    Environment env;
    env.options = options;
    env.state = dir.path() / "state";
    const std::vector<std::string> args = {fs::to_text(drw_driver("splitter.vxd"))};
    CB_CHECK_EQ(command(args, env, say), 0);
    CB_CHECK(!said.empty());
    CB_CHECK_EQ(said.front(), "splitter.vxd: 499 instructions, 0 (0%) written as bytes; 97 bytes of data; 1 round");
    CB_CHECK_EQ(said[1], "  built: objects same, descriptor same, services same, exports same, module same");
    CB_CHECK_EQ(said.back(), "  source: " + fs::to_text(dir.path() / "state" / "driver_source" / "splitter" / "splitter.asm"));
    CB_CHECK(std::filesystem::is_regular_file(dir.path() / "state" / "driver_source" / "splitter" / "splitter.vxd"));
});

}  // namespace
}  // namespace cb::source::driver_writer
