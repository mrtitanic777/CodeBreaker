// Tests of the whole-file writer of 32-bit programs over two real ones: lz32.dll and version.dll (Windows 95's LZ decompressor and version
// API, 378 and 612 instructions of code, import tables, base relocations). The program is read and its code found without an assembler;
// written back it is assembled by x86asm, in this process. The golden sources
// (testdata/writers/pe_lz32.golden.asm, pe_version.golden.asm) are the recorded `pe-source` output for the same two files; the
// test builds the C++ writer's source again, holds it to the golden text, and -- more to the point -- holds the image it assembles to the
// original byte for byte.

#include "source/pe_writer.hpp"

#include <algorithm>
#include <cstring>
#include <format>

#include "base/config.hpp"
#include "core/error.hpp"
#include "core/fs.hpp"
#include "core/testing.hpp"
#include "core/text.hpp"

namespace cb::source::pe_writer {
namespace {

std::filesystem::path pe_lz32() { return testing::data_path("formats/testdata/lz32.dll"); }
std::filesystem::path pe_version() { return testing::data_path("source/testdata/writers/version.dll"); }

// The text with Windows line ends as Unix ones, and without its first line (the one that names the map file).
std::string pe_without_first_line(std::string content) {
    content = text::replace_all(content, "\r\n", "\n");
    const std::size_t at = content.find('\n');
    return at == std::string::npos ? std::string() : content.substr(at + 1);
}

std::string pe_golden_text(std::string_view name) {
    return text::replace_all(fs::read_text(testing::data_path("source/testdata/writers/" + std::string(name))), "\r\n", "\n");
}

CB_TEST("source.pe_writer.the_code_of_a_program_is_found_from_its_entry_functions_and_relocations", [] {
    const Image lz32 = Image::open(pe_lz32());
    CB_CHECK_EQ(lz32.instruction_count(), 368u);
    CB_CHECK_EQ(Image::open(pe_version()).instruction_count(), 601u);
    CB_CHECK(!lz32.function_starts().empty());
    for (const Va start : lz32.function_starts()) CB_CHECK(lz32.instructions().contains(start));   // a function starts where an instruction is
    // the entry point is a function; every instruction's bytes are the file's bytes at its place
    CB_CHECK(lz32.function_starts().contains(lz32.image_base() + lz32.pe().header().entry_rva));
    for (const auto& [va, insn] : lz32.instructions()) {
        const auto at = lz32.pe().file_offset(va - lz32.image_base());
        CB_CHECK(at.has_value());
        CB_CHECK(std::equal(insn.raw().begin(), insn.raw().end(), lz32.pe().data().begin() + static_cast<std::ptrdiff_t>(*at)));
    }
    // a relocated place is never cut by an instruction: it lies whole in the displacement or the immediate of the one holding it
    for (const auto& [site, value] : lz32.relocated()) {
        for (std::uint32_t back = 1; back < 4; ++back) {
            const auto start = lz32.instructions().find(site - back);
            if (start != lz32.instructions().end()) CB_CHECK(start->second.size <= back || start->first + start->second.size >= site + 4);
        }
    }
    CB_CHECK(!lz32.relocated().empty());
});

CB_TEST("source.pe_writer.a_place_asked_for_has_a_label", [] {
    const Image plain = Image::open(pe_version());
    const fs::ScopedTempDir dir("cb_pe_writer");
    Options o;
    const auto inside = std::next(plain.instructions().find(*plain.function_starts().begin()));   // the second instruction of a function: nothing names it
    o.marks = {inside->first, inside->first + inside->second.size};
    const Result r = reconstruct(pe_version(), dir.path(), o);
    CB_CHECK(r.same);
    CB_CHECK(fs::read_text(r.source).find(std::format("\nL{:x}:", inside->first)) != std::string::npos);
    CB_CHECK(!r.imports.empty());
    // a function nothing in the program tells of, by a symbol file
    CB_CHECK(Image::open(pe_version(), {inside->first}).function_starts().contains(inside->first));
});

// SHDOCVW and MSHTML keep the texts and the identifiers their functions name behind their code: each was read as instructions.
CB_TEST("source.pe_writer.a_text_of_16_bit_characters_and_an_identifier_are_no_code", [] {
    const Image lz32 = Image::open(pe_lz32());
    const Va base = lz32.image_base();
    const formats::pe::Section& code = lz32.pe().sections().front();
    const Va place = base + code.virtual_address + code.raw_size - 0x20;   // (the zeros the section is filled up with)
    std::optional<Va> site;   // an address an instruction has as its number
    for (const auto& [at, value] : lz32.relocated())
        for (const auto& [start, insn] : lz32.instructions())
            if (at == start + insn.imm_offset && insn.imm_size == 4 && start < at) site = at;
    CB_CHECK(site.has_value());
    const auto read_as_code = [&](const Bytes& there) {
        Bytes file(lz32.pe().data().begin(), lz32.pe().data().end());
        const std::size_t to = static_cast<std::size_t>(*lz32.pe().file_offset(place - base)), from = static_cast<std::size_t>(*lz32.pe().file_offset(*site - base));
        CB_CHECK(std::all_of(file.begin() + static_cast<std::ptrdiff_t>(to), file.begin() + static_cast<std::ptrdiff_t>(to) + 0x20, [](std::uint8_t c) { return c == 0; }));
        std::ranges::copy(there, file.begin() + static_cast<std::ptrdiff_t>(to));
        for (int k = 0; k < 4; ++k) file[from + static_cast<std::size_t>(k)] = static_cast<std::uint8_t>(place >> (8 * k));
        return Image(formats::pe::Image::parse(std::move(file), "changed.dll"), "changed.dll").instructions().contains(place);
    };
    CB_CHECK(read_as_code({0xB8, 1, 0, 0, 0, 0xC3}));                                                            // mov eax, 1 / ret
    CB_CHECK(!read_as_code({'A', 0, 'l', 0, 'i', 0, 'g', 0, 'n', 0, 'L', 0, 'e', 0, 'f', 0, 't', 0, 0, 0}));
    CB_CHECK(!read_as_code({'U', 'R', 'L', 0, 'C', 'L', 'S', 'I', 'D', 0}));
    CB_CHECK(!read_as_code({0xEB, 0x14, 2, 0, 0, 0, 0, 0, 0xC0, 0, 0, 0, 0, 0, 0, 0x46}));                      // {000214EB-0000-0000-C000-000000000046}
    CB_CHECK(!read_as_code({0xE8, 0xB1, 0x3B, 0x16, 0, 0x6E, 0xCF, 0x11, 0x83, 0x7A, 0x48, 0xDC, 4, 0xC1, 0, 0}));   // {163BB1E8-6E00-11CF-837A-48DC04C10000}
});

// `push 407140h`, where a switch of DDHELP goes, is "h@q@" and a zero: read as a text, the switch went to a copy of it among the data.
CB_TEST("source.pe_writer.an_instruction_with_an_address_that_reads_as_a_text_is_code", [] {
    const Image lz32 = Image::open(pe_lz32());
    const Va base = lz32.image_base();
    const formats::pe::Section& code = lz32.pe().sections().front();
    const std::uint32_t place = code.virtual_address + code.raw_size - 0x20;   // (the zeros the section is filled up with)
    std::vector<std::pair<Va, Va>> numbers;   // the addresses instructions have as their numbers: {the word, the instruction}
    for (const auto& [at, value] : lz32.relocated())
        for (const auto& [start, insn] : lz32.instructions())
            if (at == start + insn.imm_offset && insn.imm_size == 4 && start < at) numbers.emplace_back(at, start);
    CB_CHECK(numbers.size() >= 2);
    const auto read_as_code = [&](const Bytes& code_bytes, bool relocated) {
        Bytes file(lz32.pe().data().begin(), lz32.pe().data().end());
        const auto in_file = [&](std::uint32_t rva) { return static_cast<std::size_t>(*lz32.pe().file_offset(rva)); };
        std::ranges::copy(code_bytes, file.begin() + static_cast<std::ptrdiff_t>(in_file(place)));
        const std::size_t from = in_file(static_cast<std::uint32_t>(numbers.front().first - base));
        for (int k = 0; k < 4; ++k) file[from + static_cast<std::size_t>(k)] = static_cast<std::uint8_t>((base + place) >> (8 * k));
        if (relocated) {   // the last number's entry of the relocation table, made that of the number pushed here
            const auto directory = lz32.pe().data_directories()[5];
            const std::uint32_t old = static_cast<std::uint32_t>(numbers.back().first - base), page = place & ~0xFFFu;
            CB_CHECK_EQ(old & ~0xFFFu, page);
            bool changed = false;
            for (std::size_t at = in_file(directory.rva), end = at + directory.size; at + 8 <= end && !changed;) {
                const auto word = [&](std::size_t o) { return static_cast<std::uint32_t>(file[o] | file[o + 1] << 8 | file[o + 2] << 16 | static_cast<std::uint32_t>(file[o + 3]) << 24); };
                const std::size_t size = word(at + 4);
                for (std::size_t o = at + 8; word(at) == page && o + 2 <= at + size && !changed; o += 2) {
                    const std::uint32_t entry = file[o] | static_cast<std::uint32_t>(file[o + 1]) << 8;
                    if (entry != (0x3000u | (old & 0xFFF))) continue;
                    const std::uint32_t now = 0x3000u | ((place + 1) & 0xFFF);
                    file[o] = static_cast<std::uint8_t>(now);
                    file[o + 1] = static_cast<std::uint8_t>(now >> 8);
                    changed = true;
                }
                if (size == 0) break;
                at += size;
            }
            CB_CHECK(changed);
        }
        return Image(formats::pe::Image::parse(std::move(file), "changed.dll"), "changed.dll").instructions().contains(base + place);
    };
    const Bytes push{0x68, 0x40, 0x71, 0x40, 0, 0xC3};   // push 407140h / ret
    // push ebp / push 3027h / call the entry / ret: "Uh'0" and a zero, but the call goes to code (JOY.CPL's cases of a `switch`)
    Bytes calls{0x55, 0x68, 0x27, 0x30, 0, 0, 0xE8, 0, 0, 0, 0, 0xC3};
    const std::uint32_t distance = lz32.pe().header().entry_rva - (place + 11);
    for (int k = 0; k < 4; ++k) calls[7 + static_cast<std::size_t>(k)] = static_cast<std::uint8_t>(distance >> (8 * k));
    CB_CHECK(read_as_code(calls, false));
    CB_CHECK(!read_as_code({0x55, 0x68, 0x27, 0x30, 0, 0, 0xC3}, false));
    // mov eax, [407140h] / wait / mov ecx, [esi] / ret: waits for the coprocessor behind an instruction that names an address (D3DIM)
    CB_CHECK(read_as_code({0xA1, 0x40, 0x71, 0x40, 0, 0x9B, 0x8B, 0x0E, 0xC3}, true));
    CB_CHECK(!read_as_code({0xA1, 0x40, 0x71, 0x40, 0, 0x9B, 0x8B, 0x0E, 0xC3}, false));
    CB_CHECK(read_as_code(push, true));
    CB_CHECK(!read_as_code(push, false));   // (nothing says those are not the four characters)
});

CB_TEST("source.pe_writer.a_writing_labels_what_is_pointed_at_and_names_each_import_and_the_entry", [] {
    Image image = Image::open(pe_lz32());
    const flat_rounds::Source<Va> marked = image.source({}, true);
    const std::string& text = marked.text;
    const Va base = image.image_base();
    CB_CHECK(text.starts_with("; lz32.dll -- assembled with NASM: nasm -f bin -o lz32.dll this file\nbits 32\nIMAGE equ 0x"));
    CB_CHECK(text.find("section hdr start=0 vstart=0x" + text::lower(std::format("{:x}", base)) + " align=1") != std::string::npos);
    CB_CHECK(text.find("; the entry point") != std::string::npos);
    CB_CHECK(text.find("__imp_") != std::string::npos);                      // the import address table's slots are labels
    CB_CHECK(text.find("-IMAGE") != std::string::npos);                       // the import directory's RVAs are expressions
    CB_CHECK(text.find("progbits start=0x") != std::string::npos);
    // every instruction is on a line of its own that the line map names (the rounds read the assembler's complaints by it)
    CB_CHECK(marked.instruction_at_line.size() >= image.instruction_count());
    // the L2 tree of the last writing: a fragment for the headers, one per section and per function
    CB_CHECK(!image.assembly().lines().empty());
    // with nothing marked, a label stands only where something points
    const std::string unmarked = image.source({}, false).text;
    CB_CHECK(unmarked.size() < text.size());
});

CB_TEST("source.pe_writer.an_instruction_that_is_written_as_bytes_keeps_its_mnemonic_beside_it", [] {
    Image image = Image::open(pe_lz32());
    std::set<Va> raw;
    const Va first = image.instructions().begin()->first;
    raw.insert(first);
    const std::string text = image.source(raw, true).text;
    const x86_flat::Insn& insn = image.instructions().begin()->second;
    const std::string expected_comment = "; " + std::string(text::trim(insn.mnemonic + " " + insn.op_str));
    CB_CHECK(text.find("db 0x") != std::string::npos);
    CB_CHECK(text.find(expected_comment) != std::string::npos);
});

CB_TEST("source.pe_writer.the_programs_build_back_the_same_and_the_source_is_the_recorded_source", [] {
    struct Case {
        std::filesystem::path program;
        std::string golden;
        std::size_t instructions, raw;
    };
    for (const Case& c : {Case{pe_lz32(), "pe_lz32.golden.asm", 368, 0}, Case{pe_version(), "pe_version.golden.asm", 601, 0}}) {
        fs::ScopedTempDir dir("cb_pe_writer");
        std::vector<std::string> said;
        const Result r = reconstruct(c.program, dir.path(), {.say = [&](std::string_view line) { said.emplace_back(line); }});
        CB_CHECK(r.same);
        CB_CHECK(r.image.has_value());
        CB_CHECK_EQ(r.instructions, c.instructions);
        CB_CHECK_EQ(r.raw, c.raw);
        CB_CHECK_EQ(r.rounds, 1u);
        CB_CHECK(r.source == dir.path() / (text::lower(fs::to_text(c.program.filename())) + ".asm"));
        CB_CHECK(!said.empty());
        CB_CHECK(fs::read_file(*r.image) == fs::read_file(c.program));
        CB_CHECK(pe_without_first_line(fs::read_text(r.source)) == pe_golden_text(c.golden));
    }
});

CB_TEST("source.pe_writer.two_sections_of_one_name_build_back_the_same", [] {
    fs::ScopedTempDir dir("cb_pe_writer");
    Bytes file = fs::read_file(pe_lz32());
    const std::size_t header = file[0x3C] | file[0x3D] << 8 | file[0x3E] << 16 | static_cast<std::size_t>(file[0x3F]) << 24;
    const std::size_t table = header + 24 + (file[header + 20] | file[header + 21] << 8);
    CB_CHECK((file[header + 6] | file[header + 7] << 8) >= 2);
    std::copy_n(file.begin() + static_cast<std::ptrdiff_t>(table), 8, file.begin() + static_cast<std::ptrdiff_t>(table + 40));
    const std::filesystem::path twin = dir.path() / "twin.dll";
    fs::write_file(twin, file);
    const Result r = reconstruct(twin, dir.path() / "out", {.stub = KeepStub{}});
    CB_CHECK(r.same);
    CB_CHECK(fs::read_file(*r.image) == file);
});

CB_TEST("source.pe_writer.a_stub_given_as_bytes_is_included_in_front_of_the_header", [] {
    fs::ScopedTempDir dir("cb_pe_writer");
    // the program's DOS stub is what lies before its new header
    const Bytes file = fs::read_file(pe_lz32());
    const std::size_t stub_size = Image::open(pe_lz32()).pe().header().e_lfanew;
    fs::write_file(dir.path() / "stub.bin", ByteView(file).first(stub_size));
    const Result r = reconstruct(pe_lz32(), dir.path() / "out", {.stub = dir.path() / "stub.bin"});
    CB_CHECK(r.same);
    CB_CHECK(fs::read_text(r.source).find("incbin \"") != std::string::npos);
    // and KeepStub writes the stub as data
    const Result kept = reconstruct(pe_lz32(), dir.path() / "kept", {.stub = KeepStub{}});
    CB_CHECK(kept.same);
    CB_CHECK(fs::read_text(kept.source).find("incbin") == std::string::npos);
});

CB_TEST("source.pe_writer.the_stub_finder_is_asked_with_the_file_and_where_its_header_is", [] {
    fs::ScopedTempDir dir("cb_pe_writer");
    std::size_t asked_size = 0;
    std::uint64_t asked_header = 0;
    const FindStub finder = [&](ByteView file, std::uint64_t header, const std::filesystem::path&, const std::function<void(std::string_view)>&) {
        asked_size = file.size();
        asked_header = header;
        return std::optional<std::filesystem::path>();   // (no source for the stub: its bytes are kept)
    };
    const Result r = reconstruct(pe_lz32(), dir.path(), {.find_stub = finder});
    CB_CHECK(r.same);
    CB_CHECK_EQ(asked_size, fs::read_file(pe_lz32()).size());
    CB_CHECK_EQ(asked_header, Image::open(pe_lz32()).pe().header().e_lfanew);
});

CB_TEST("source.pe_writer.errors_files_that_are_not_pe_programs", [] {
    fs::ScopedTempDir dir("cb_pe_writer");
    fs::write_file(dir.path() / "junk.dll", Bytes(512, 0x41));
    CB_CHECK_THROWS_AS(FormatError, Image::open(dir.path() / "junk.dll"));
    CB_CHECK_THROWS_AS(NotFoundError, Image::open(dir.path() / "absent.dll"));
    CB_CHECK_THROWS_AS(FormatError, Image::open(testing::data_path("formats/testdata/lzexpand.dll")));   // (an NE file)
    // damaged: the headers cut short, and a table that lies about where it is
    const Bytes file = fs::read_file(pe_lz32());
    fs::write_file(dir.path() / "short.dll", ByteView(file).first(0x90));
    CB_CHECK_THROWS_AS(FormatError, Image::open(dir.path() / "short.dll"));
});

CB_TEST("source.pe_writer.the_command_prints_what_was_done_and_exits_by_whether_it_came_back_the_same", [] {
    std::vector<std::string> lines;
    const auto say = [&](std::string_view line) { lines.emplace_back(line); };
    fs::ScopedTempDir dir("cb_pe_writer");
    Environment env{.state = dir.path() / "state", .find_stub = nullptr};
    // no program named: the usage, and exit 2
    CB_CHECK_EQ(command({}, env, say), 2);
    CB_CHECK(!lines.empty() && lines.back().find("pe-source <program> [--out DIR] [--stub SOURCE.ASM] [--keep-stub]") != std::string::npos);
    CB_CHECK_THROWS_AS(UsageError, command(std::vector<std::string>{"x.dll", "--out"}, env, say));
    CB_CHECK_THROWS_AS(UsageError, command(std::vector<std::string>{"x.dll", "--stub"}, env, say));
    lines.clear();
    const std::vector<std::string> args = {fs::to_text(pe_lz32()), "--keep-stub", "--out", fs::to_text(dir.path() / "o")};
    CB_CHECK_EQ(command(args, env, say), 0);
    CB_CHECK(lines.back().find("lz32.dll: 368 instructions, 0 (0%) written as bytes; 1 round; builds back THE SAME") != std::string::npos);
    CB_CHECK(std::filesystem::is_regular_file(dir.path() / "o" / "lz32.dll.asm"));
    // with no --out the folder is <state>/pe_source/<name>
    CB_CHECK_EQ(command(std::vector<std::string>{fs::to_text(pe_lz32())}, env, say), 0);
    CB_CHECK(std::filesystem::is_regular_file(dir.path() / "state" / "pe_source" / "lz32" / "lz32.dll.asm"));
    // --stub FILE is the assembled stub to include
    const Bytes file = fs::read_file(pe_lz32());
    fs::write_file(dir.path() / "stub.bin", ByteView(file).first(Image::open(pe_lz32()).pe().header().e_lfanew));
    const std::vector<std::string> with_stub = {fs::to_text(pe_lz32()), "--stub", fs::to_text(dir.path() / "stub.bin"), "--out", fs::to_text(dir.path() / "s")};
    CB_CHECK_EQ(command(with_stub, env, say), 0);
    CB_CHECK(fs::read_text(dir.path() / "s" / "lz32.dll.asm").find("incbin") != std::string::npos);
});


// A 32-bit program of one section (`code` at its entry, image base 0x400000) built by hand: only what the reader needs.
Bytes pe_with_code(ByteView code) {
    Bytes f(0x400, 0);
    const auto put = [&](std::size_t at, std::uint32_t v, int n) {
        for (int i = 0; i < n; ++i) f[at + static_cast<std::size_t>(i)] = static_cast<std::uint8_t>(v >> (8 * i));
    };
    put(0, 0x5A4D, 2);
    put(0x3C, 0x40, 4);                       // e_lfanew
    put(0x40, 0x4550, 4);                     // the PE signature
    put(0x44, 0x14C, 2);                      // i386
    put(0x46, 1, 2);                          // one section
    put(0x54, 0xE0, 2);                       // optional header size
    put(0x56, 0x2102, 2);                     // a DLL, 32-bit
    put(0x58, 0x10B, 2);
    put(0x68, 0x1000, 4);                     // entry
    put(0x74, 0x400000, 4);                   // image base
    put(0x78, 0x1000, 4);                     // section alignment
    put(0x7C, 0x200, 4);                      // file alignment
    put(0x88, 4, 2);                          // subsystem version
    put(0x90, 0x2000, 4);                     // size of image
    put(0x94, 0x200, 4);                      // size of headers
    put(0x9C, 2, 2);                          // subsystem
    put(0xB4, 16, 4);                         // data directories
    const std::size_t sec = 0x58 + 0xE0;
    std::memcpy(&f[sec], ".text", 5);
    put(sec + 8, static_cast<std::uint32_t>(code.size()), 4);
    put(sec + 12, 0x1000, 4);
    put(sec + 16, 0x200, 4);
    put(sec + 20, 0x200, 4);
    put(sec + 36, 0x60000020, 4);
    std::copy(code.begin(), code.end(), f.begin() + 0x200);
    return f;
}

// GDI32's GetClipRgn: the table of a switch on 1, 2 .. is named by the place an entry in front of it, inside the instruction there.
CB_TEST("source.pe_writer.a_table_read_from_its_second_entry_on_is_named_by_the_table", [] {
    const Bytes code = {0x8B, 0x4C, 0x24, 0x04,                     // 401000: mov ecx, [esp + 4]
                        0xFF, 0x24, 0x8D, 0x13, 0x10, 0x40, 0x00,   // 401004: jmp [ecx*4 + 401013h]
                        0xB8, 0x01, 0x00, 0x00, 0x00, 0xC3,         // 40100B: mov eax, 1 / ret
                        0xB8, 0x02, 0x00, 0x00, 0x00, 0xC3,         // 401011: mov eax, 2 / ret
                        0x0B, 0x10, 0x40, 0x00, 0x11, 0x10, 0x40, 0x00};   // 401017: the table, for 1 and 2
    Bytes file = pe_with_code(code);
    // its relocations, behind the code: 401007h, 401017h, 40101Bh
    const Bytes relocations = {0x00, 0x10, 0, 0, 0x10, 0, 0, 0, 0x07, 0x30, 0x17, 0x30, 0x1B, 0x30, 0, 0};
    std::copy(relocations.begin(), relocations.end(), file.begin() + 0x300);
    file[0x58 + 0x60 + 5 * 8] = 0x00, file[0x58 + 0x60 + 5 * 8 + 1] = 0x11, file[0x58 + 0x60 + 5 * 8 + 4] = 0x10;
    file[0x58 + 0xE0 + 8 + 1] = 0x02;   // (the section is as long as its bytes in the file)
    Image image(formats::pe::Image::parse(file, "tbl.dll"), "tbl.dll");
    CB_CHECK(image.relocated().contains(0x401007));
    const std::string text = image.source({}, true).text;
    CB_CHECK_EQ(text.find("401017-4") != std::string::npos ? std::string() : text, std::string());
    CB_CHECK(text.find("L401011+2") == std::string::npos);
});

CB_TEST("source.pe_writer.the_numbers_behind_a_drivers_call_of_another_are_no_instructions", [] {
    const Bytes code = {0xE8, 0x07, 0x00, 0x00, 0x00,               // 401000: call 40100Ch
                        0xCD, 0x20, 0x02, 0x00, 0xA2, 0x04,         // 401005: a call of service 2 of the driver 4A2h
                        0xC3,                                       // 40100B: ret
                        0xCD, 0x20, 0x03, 0x80, 0xA2, 0x04,         // 40100C: a jump to service 3
                        0x04, 0x20};                                // 401012: no instruction goes on here
    Bytes file = pe_with_code(code);
    const auto starts = [](const Image& image) {
        std::vector<Va> out;
        for (const auto& [at, insn] : image.instructions()) out.push_back(at);
        return out;
    };
    file[0x9C] = 1;   // (a driver)
    Image driver(formats::pe::Image::parse(file, "drv.sys"), "drv.sys");
    CB_CHECK(starts(driver) == std::vector<Va>({0x401000, 0x401005, 0x40100B, 0x40100C}));
    const std::string text = driver.source({}, true).text;
    CB_CHECK_EQ(text.find("db 0xcd,0x20,0x02,0x00,0xa2,0x04") != std::string::npos ? std::string() : text, std::string());
    file[0x9C] = 2;   // (a program has no such calls: `int 20h` alone)
    CB_CHECK(starts(Image(formats::pe::Image::parse(file, "drv.exe"), "drv.exe")).at(2) == 0x401007);
});

CB_TEST("source.pe_writer.a_table_whose_first_index_puts_it_in_front_of_the_module_is_named_by_the_table", [] {
    const Bytes code = {0x8B, 0x54, 0x24, 0x04,                     // 401000: mov edx, [esp + 4]
                        0x81, 0xFA, 0x00, 0x14, 0x00, 0x00,         // 401004: cmp edx, 1400h
                        0x72, 0x07,                                 // 40100A: jb 401013h
                        0x0F, 0xB6, 0x82, 0x14, 0xFC, 0x3F, 0x00,   // 40100C: movzx eax, byte [edx + 3FFC14h]
                        0xC3,                                       // 401013: ret
                        0x06, 0x07, 0x06, 0x07};                    // 401014: the table, for 1400h and on
    Bytes file = pe_with_code(code);
    const Bytes relocations = {0x00, 0x10, 0, 0, 0x0C, 0, 0, 0, 0x0F, 0x30, 0, 0};
    std::copy(relocations.begin(), relocations.end(), file.begin() + 0x300);
    file[0x58 + 0x60 + 5 * 8] = 0x00, file[0x58 + 0x60 + 5 * 8 + 1] = 0x11, file[0x58 + 0x60 + 5 * 8 + 4] = 0x0C;
    file[0x58 + 0xE0 + 8 + 1] = 0x02;
    Image image(formats::pe::Image::parse(file, "far.dll"), "far.dll");
    const std::string text = image.source({}, true).text;
    CB_CHECK_EQ(text.find("401014-5120") != std::string::npos ? std::string() : text, std::string());
    CB_CHECK(text.find("0x3ffc14") == std::string::npos);
});

CB_TEST("source.pe_writer.a_scaled_index_is_written_nosplit_so_the_assembler_keeps_it_one_register", [] {
    // mov eax, [ecx*4 + 0x10]; mov edx, fs:[ebx*8]; ret
    const Bytes code = {0x8B, 0x04, 0x8D, 0x10, 0x00, 0x00, 0x00, 0x64, 0x8B, 0x14, 0xDD, 0x00, 0x00, 0x00, 0x00, 0xC3};
    Image image(formats::pe::Image::parse(pe_with_code(code), "idx.dll"), "idx.dll");
    CB_CHECK_EQ(image.instruction_count(), 3u);
    const std::string text = image.source({}, true).text;
    CB_CHECK(text.find("mov eax, dword [nosplit ecx*4 + 0x10]") != std::string::npos);
    CB_CHECK(text.find("[fs:nosplit ebx*8") != std::string::npos);
    for (const char c : text) CB_CHECK(c >= 0x20 || c == '\n' || c == '\r' || c == '\t');   //
});

}  // namespace
}  // namespace cb::source::pe_writer