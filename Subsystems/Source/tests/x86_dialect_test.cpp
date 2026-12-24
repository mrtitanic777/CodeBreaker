// cb-unity: alone
// Tests of the MASM dialect of the whole-file x86 writers (source/x86_dialect): the one printer, over small sources written by hand and over the writers'
// own programs. The byte checks assemble the MASM with x86asm's MASM mode (build/x86asm, `--masm`), the assembler of this checkout that accepts MASM;
// no period ml.exe is run here.

#include "source/x86_dialect.hpp"

#include <format>

#include "toolchain/x86asm/x86asm.hpp"
#include "core/error.hpp"
#include "core/fs.hpp"
#include "core/testing.hpp"
#include "core/text.hpp"
#include "formats/orbis_test_image.hpp"
#include "source/le_writer.hpp"
#include "source/ne_writer.hpp"
#include "source/pe_writer.hpp"
#include "source/x64_writer.hpp"

namespace cb::source::x86_dialect {
namespace {

// What the writers define for `mov_ a, b` (the register-to-register form with the direction bit set), 16 bits.
constexpr const char* kPrelude16 = R"(%assign _r_bp 5
%assign _r_sp 4
%assign _w_bp 1
%assign _w_sp 1
%macro _rr 3
  %if _w_%2 == 2
    db 0x66
  %endif
  db (%1) | 2 | (_w_%2 > 0), 0xC0 | (_r_%2 << 3) | _r_%3
%endmacro
%define mov_ _rr 0x88,
)";

// A 16-bit program of two sections (a data one with a table of words, and code) in the writers' spelling.
std::string source16() {
    return std::string("; t.dll -- assembled with NASM: nasm -f bin -o t.dll this-file\nbits 16\nSHIFT equ 4\n") + kPrelude16 + R"(
section part0 align=1 vstart=0x0
    db 0x4d, 0x5a, 'abc'
    dw 0x300 >> SHIFT, seg1_end
    times 3 db 0xcc
section seg1 progbits align=1 vstart=0
s1_L0:
    push bp
    mov_ bp, sp
    mov ax, word [bp + 6]
    mov word [es:si], ax
    cmp ax, 1
    jne short s1_L0
    push 0x10
    call s1_L0+1
    add ax, strict word 5
    jmp s1_L9
    db 0x9a                                 ; lcall 0, 0xffff
s1_L9:
    retf
seg1_end:
)";
}

// A 32-bit program: code at 0x1000 and data at 0x2000 that points at it.
std::string source32() {
    return R"(; t.exe -- assembled with NASM: nasm -f bin -o t.exe this-file
bits 32
IMAGE equ 0x10000
section .text progbits align=1 vstart=0x1000
Lbase:
    push ebp
    mov eax, dword [Ldata]
    push dword Ldata
    mov ebx, Lend
    call Lbase+1
    jmp Lend
    db 0xcc
Lend:
    lea eax, [ebx + ecx*4 + 0x10]
    ret 0xc
section .data progbits align=1 vstart=0x2000
Ldata:
    dd Lbase, Lend-Lbase, Lbase-IMAGE
    db "ok", 0
    times 3 db 0xcc
section .bss nobits vstart=0x3000
    resb 0x20
)";
}

// The assembled file's text without its first line (the one that names the map file, which holds the folder).
std::string without_first_line(std::string content) {
    const std::size_t at = content.find('\n');
    return at == std::string::npos ? std::string() : content.substr(at + 1);
}

bool has(const std::string& text, std::string_view piece) { return text.find(piece) != std::string::npos; }

CB_TEST("source.x86_dialect.the_dialects_are_named_nasm_and_masm", [] {
    CB_CHECK(parse("nasm") == Dialect::Nasm);
    CB_CHECK(parse("MASM") == Dialect::Masm);
    CB_CHECK(!parse("gas").has_value());
    CB_CHECK_EQ(name(Dialect::Masm), "masm");
    CB_CHECK_EQ(name(Dialect::Nasm), "nasm");
});

CB_TEST("source.x86_dialect.a_16_bit_source_is_written_as_masm_segments_and_assembles_back_to_the_same_bytes", [] {
    const Printed p = to_masm(source16());
    // the head, the processor, a segment per section, the macros gone and their rows written as bytes
    CB_CHECK(has(p.text, "; t.dll -- MASM source"));
    CB_CHECK(has(p.text, ".386p\n"));
    CB_CHECK(!has(p.text, ".model"));   // (16 bits)
    CB_CHECK(has(p.text, "part0 segment byte public use16"));
    CB_CHECK(has(p.text, "seg1 segment byte public use16"));
    CB_CHECK(has(p.text, "part0 ends"));
    CB_CHECK(has(p.text, "seg1 ends"));
    CB_CHECK(p.text.ends_with("end\n"));
    CB_CHECK(!has(p.text, "%"));
    CB_CHECK(has(p.text, "SHIFT equ 4"));
    CB_CHECK(has(p.text, "dw 300h SHR SHIFT, seg1_end"));
    CB_CHECK(has(p.text, "db 3 dup (0cch)"));
    CB_CHECK(has(p.text, "mov word ptr es:[si], ax"));
    CB_CHECK(has(p.text, "mov ax, word ptr [bp + 6]"));
    CB_CHECK(has(p.text, "push offset s1_L0") == false);   // (a push of a number stays a number)
    CB_CHECK(has(p.text, "push 10h"));
    CB_CHECK(has(p.text, "call s1_L0+1"));
    CB_CHECK(has(p.text, "jne short s1_L0"));
    CB_CHECK(has(p.text, "jmp short s1_L9"));
    CB_CHECK(has(p.text, "db  08Bh, 0ECh   ; mov_ bp, sp"));
    // `strict word` asked for the long form MASM cannot be asked for: its bytes
    CB_CHECK(has(p.text, "db  005h, 005h, 000h   ; add ax, strict word 5"));
    CB_CHECK(p.verified);
    CB_CHECK_EQ(p.as_bytes, 2u);   // (the strict one and a cmp MASM writes in another form)
    CB_CHECK(p.note.empty());
    // the same bytes as NASM's, from the two assemblers
    const std::optional<Bytes> masm = assemble_masm(p.text);
    CB_CHECK(masm.has_value());
    build::x86asm::Request request;
    request.cwd = "/w";
    request.args = {"-f", "bin", "-w-all", "-o", "t.bin", "t.asm"};
    const std::string nasm_source = source16();
    request.files["/w/t.asm"] = Bytes(nasm_source.begin(), nasm_source.end());
    const build::x86asm::Result nasm = build::x86asm::assemble(request);
    CB_CHECK_EQ(nasm.messages, std::string());
    CB_CHECK_EQ(nasm.exit, 0);
    CB_CHECK(masm.has_value() && nasm.files.at("t.bin") == *masm);
});

CB_TEST("source.x86_dialect.a_32_bit_source_is_flat_model_with_org_offset_and_ptr", [] {
    const Printed p = to_masm(source32());
    CB_CHECK(has(p.text, ".386p\n.model flat\n"));
    CB_CHECK(has(p.text, "_text segment byte public use32"));
    CB_CHECK(has(p.text, "        org 1000h"));
    CB_CHECK(has(p.text, "        org 2000h"));
    CB_CHECK(has(p.text, "_data segment byte public use32"));
    CB_CHECK(has(p.text, "_bss segment byte public use32"));
    CB_CHECK(has(p.text, "IMAGE equ 10000h"));
    CB_CHECK(has(p.text, "mov eax, dword ptr [Ldata]"));
    CB_CHECK(has(p.text, "push offset Ldata"));          // `push dword Ldata`
    CB_CHECK(has(p.text, "mov ebx, offset Lend"));
    CB_CHECK(has(p.text, "jmp short Lend"));
    CB_CHECK(has(p.text, "lea eax, [ebx + ecx*4 + 10h]"));
    CB_CHECK(has(p.text, "dd Lbase, Lend-Lbase, Lbase-IMAGE"));
    CB_CHECK(has(p.text, "db \"ok\", 0"));
    CB_CHECK(has(p.text, "db 20h dup (?)"));
    CB_CHECK(p.verified);
    CB_CHECK_EQ(p.as_bytes, 0u);
    // what NASM made of each section, in the place MASM puts it (after the zeros its `org` leaves)
    const std::optional<Bytes> masm = assemble_masm(p.text);
    CB_CHECK(masm.has_value());
    build::x86asm::Request request;
    request.cwd = "/w";
    request.args = {"-f", "bin", "-w-all", "-o", "t.bin", "t.asm"};
    const std::string nasm_source = source32();
    request.files["/w/t.asm"] = Bytes(nasm_source.begin(), nasm_source.end());
    const build::x86asm::Result nasm = build::x86asm::assemble(request);
    CB_CHECK_EQ(nasm.messages, std::string());
    CB_CHECK_EQ(nasm.exit, 0);
    // (NASM keeps the .bss out of the file; MASM's bytes go on with its 0x20 zeros)
    const Bytes& want = nasm.files.at("t.bin");
    CB_CHECK(masm.has_value() && masm->size() == want.size() + 0x20 && std::equal(want.begin(), want.end(), masm->begin()));
});

CB_TEST("source.x86_dialect.an_incbin_is_written_as_db_rows_and_a_missing_file_is_an_error", [] {
    const std::string source = "bits 16\nsection a align=1 vstart=0\n    incbin \"stub.bin\"\n    db 1\n";
    PrintOptions options;
    options.read = [](const std::string& path) -> std::optional<Bytes> {
        if (path.ends_with("stub.bin")) return Bytes{0x4d, 0x5a, 0x90};
        return std::nullopt;
    };
    const Printed p = to_masm(source, options);
    CB_CHECK(has(p.text, "db  04Dh, 05Ah, 090h   ; incbin \"stub.bin\""));
    options.read = [](const std::string&) -> std::optional<Bytes> { return std::nullopt; };
    CB_CHECK_THROWS_AS(ToolError, to_masm(source, options));
});

CB_TEST("source.x86_dialect.a_section_at_a_32_bit_programs_base_is_written_and_checked_without_padding", [] {
    const Printed p = to_masm("bits 32"+std::string(1, 10)+"section .text progbits align=1 vstart=0xbfea1000"+std::string(1, 10)+"L:"+std::string(1, 10)+"    ret"+std::string(1, 10));
    CB_CHECK(p.verified);
    CB_CHECK(has(p.text, "        org 0BFEA1000h"));
});

CB_TEST("source.x86_dialect.the_x64_writer_writes_ml64_source_beside_the_nasm_one", [] {
    namespace ot = formats::orbis_test;
    fs::ScopedTempDir dir("cb_x64_masm");
    x64_writer::Image image;
    image.name = "demo";
    image.file = ot::elf();
    image.runs = {{0, 0x1000, 0, false, false}, {0x1000, 0x80, 0x1000, true, true}, {0x1080, static_cast<std::uint32_t>(ot::kElfSize - 0x1080), 0, false, false}};
    image.entries = {0x1000};
    image.head = "; test";
    const std::string nasm_before = [&] {
        fs::ScopedTempDir other("cb_x64_nasm");
        const image_writer::Written plain = x64_writer::write(image, other.path());
        CB_CHECK(!plain.masm_source.has_value());
        return without_first_line(fs::read_text(plain.source));
    }();
    const image_writer::Written r = x64_writer::write(image, dir.path(), Dialect::Masm);
    CB_CHECK(r.same);
    CB_CHECK(without_first_line(fs::read_text(r.source)) == nasm_before);   // the NASM source is the same with or without the MASM beside it
    CB_CHECK(r.masm_source.has_value());
    const std::string masm = r.masm_source ? fs::read_text(*r.masm_source) : std::string();
    CB_CHECK(has(masm, "; test"));
    CB_CHECK(!has(masm, ".386p"));         // (ml64)
    CB_CHECK(!has(masm, ".model"));
    CB_CHECK(has(masm, "_s1 segment align(1) 'CODE'"));
    CB_CHECK(has(masm, "        org 1000h"));
    CB_CHECK(has(masm, "sub_001000:"));
    CB_CHECK(has(masm, "call sub_001020"));
    CB_CHECK(has(masm, "call qword ptr [seg_1000 + 1000h]"));   // (ml64: a [label] is RIP-relative)
    CB_CHECK(has(masm, "mov edi, 64h"));
    CB_CHECK(has(masm, "add rsp, 8"));
    CB_CHECK(!r.masm_note.empty() && has(r.masm_note, "not checked"));   // (no ml64 here)
    CB_CHECK(!has(masm, "[rel "));
    CB_CHECK(!has(masm, "default rel\n"));
    CB_CHECK(masm.ends_with("end\n"));
});

CB_TEST("source.x86_dialect.the_writers_programs_are_written_as_masm_and_nasm_is_unchanged", [] {
    // 16-bit (NE), over lzexpand.dll: every segment at vstart 0, so the whole file is checked
    {
        fs::ScopedTempDir dir("cb_ne_masm");
        const std::filesystem::path program = testing::data_path("formats/testdata/lzexpand.dll");
        const ne_writer::Result plain = ne_writer::reconstruct(program, dir.path() / "plain", {});
        const ne_writer::Result r = ne_writer::reconstruct(program, dir.path() / "masm", {.dialect = Dialect::Masm});
        CB_CHECK(plain.same && r.same);
        CB_CHECK(!plain.masm.has_value());
        CB_CHECK(without_first_line(fs::read_text(r.source)) == without_first_line(fs::read_text(plain.source)));
        CB_CHECK(r.masm.has_value());
        if (r.masm) {
            CB_CHECK(r.masm->source == dir.path() / "masm" / "lzexpand.dll.masm.asm");
            CB_CHECK(r.masm->verified);
            const std::string masm = fs::read_text(r.masm->source);
            CB_CHECK(has(masm, "seg1 segment byte public use16"));
            CB_CHECK(has(masm, "end\n"));
        }
    }
    // 32-bit (PE), over lz32.dll at 0xbfea0000: too far for the check, still written
    {
        fs::ScopedTempDir dir("cb_pe_masm");
        const std::filesystem::path program = testing::data_path("formats/testdata/lz32.dll");
        const pe_writer::Result r = pe_writer::reconstruct(program, dir.path(), {.stub = pe_writer::KeepStub{}, .dialect = Dialect::Masm});
        CB_CHECK(r.same);
        CB_CHECK(r.masm.has_value());
        if (r.masm) {
            CB_CHECK(r.masm->verified);
            const std::string masm = fs::read_text(r.masm->source);
            CB_CHECK(has(masm, ".386p\n.model flat\n"));
            CB_CHECK(has(masm, "_text segment byte public use32"));
        }
    }
    // a driver (LE)
    {
        fs::ScopedTempDir dir("cb_le_masm");
        const std::filesystem::path driver = testing::data_path("formats/testdata/srammtd.vxd");
        const le_writer::Result r = le_writer::reconstruct(driver, dir.path(), {.dialect = Dialect::Masm});
        CB_CHECK(r.same);
        CB_CHECK(r.masm.has_value());
        if (r.masm) CB_CHECK(has(fs::read_text(r.masm->source), "use32"));
    }
});

CB_TEST("source.x86_dialect.the_commands_take_a_dialect_and_refuse_another_word", [] {
    std::vector<std::string> lines;
    const auto say = [&](std::string_view line) { lines.emplace_back(line); };
    fs::ScopedTempDir dir("cb_dialect_cmd");
    const pe_writer::Environment env{.state = dir.path() / "state", .find_stub = nullptr};
    const std::string program = fs::to_text(testing::data_path("formats/testdata/lz32.dll"));
    CB_CHECK_THROWS_AS(UsageError, pe_writer::command(std::vector<std::string>{program, "--dialect", "gas"}, env, say));
    CB_CHECK_THROWS_AS(UsageError, pe_writer::command(std::vector<std::string>{program, "--dialect"}, env, say));
    lines.clear();
    CB_CHECK_EQ(pe_writer::command(std::vector<std::string>{program, "--keep-stub", "--dialect", "masm", "--out", fs::to_text(dir.path() / "m")}, env, say), 0);
    CB_CHECK(has(lines.back(), "masm:"));
    CB_CHECK(std::filesystem::is_regular_file(dir.path() / "m" / "lz32.dll.masm.asm"));
    // the default says nothing of MASM and writes none
    lines.clear();
    CB_CHECK_EQ(pe_writer::command(std::vector<std::string>{program, "--keep-stub", "--dialect", "nasm", "--out", fs::to_text(dir.path() / "n")}, env, say), 0);
    CB_CHECK(!has(lines.back(), "masm"));
    CB_CHECK(!std::filesystem::exists(dir.path() / "n" / "lz32.dll.masm.asm"));
    CB_CHECK(has(std::string(pe_writer::usage()), "--dialect nasm|masm"));
    CB_CHECK(has(std::string(ne_writer::usage()), "--dialect nasm|masm"));
    CB_CHECK(has(std::string(le_writer::usage()), "--dialect nasm|masm"));
});

}  // namespace
}  // namespace cb::source::x86_dialect
