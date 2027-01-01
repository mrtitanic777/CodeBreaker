// Tests of our own assembler (build/masm, through build/tools.hpp), called as our module builds call it and as ML is called. The bytes were compared with
// those of Microsoft's MASM 6.13.
#include <atomic>
#include <format>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "build/tools.hpp"
#include "core/fs.hpp"
#include "core/testing.hpp"

namespace cb::build {
namespace {

// A folder of its own, gone at the end.
struct Folder {
    explicit Folder(const std::string& name) : at(std::filesystem::temp_directory_path() / ("cb_masm_" + name)) {
        std::filesystem::remove_all(at);
        std::filesystem::create_directories(at);
    }
    ~Folder() {
        std::error_code ignored;
        std::filesystem::remove_all(at, ignored);
    }
    Folder(const Folder&) = delete;
    Folder& operator=(const Folder&) = delete;
    std::filesystem::path at;
};

struct Record {
    int kind;
    std::string_view bytes;   // (without its checksum)
};

std::vector<Record> records_of(std::string_view object) {
    std::vector<Record> out;
    while (object.size() >= 4) {
        const std::size_t size = static_cast<unsigned char>(object[1]) + 256U * static_cast<unsigned char>(object[2]);
        if (size == 0 || object.size() < 3 + size) break;
        out.push_back({static_cast<unsigned char>(object[0]), object.substr(3, size - 1)});
        object.remove_prefix(3 + size);
    }
    return out;
}

// The code and data of the object, in hexadecimal: the LEDATA records without their segment and offset.
std::string code_of(const std::string& object) {
    std::string out;
    for (const Record& r : records_of(object)) {
        if ((r.kind & ~1) != 0xA0) continue;
        for (const char c : r.bytes.substr((r.kind & 1) != 0 ? 5 : 3)) {
            constexpr std::string_view DIGITS = "0123456789ABCDEF";
            out += DIGITS[static_cast<unsigned char>(c) >> 4];
            out += DIGITS[c & 15];
        }
    }
    return out;
}

struct Assembled {
    tools::Run run;
    std::string object;
};

Assembled assembled(const Folder& folder, const std::string& source, std::vector<std::string> options = {}, const std::string& name = "t") {
    fs::write_text(folder.at / (name + ".asm"), source);
    options.insert(options.begin(), {"-q", "-fo=" + name + ".obj"});
    options.push_back(name + ".asm");
    Assembled out{tools::assemble(options, folder.at), {}};
    if (out.run.exit_code == 0) {
        const Bytes bytes = fs::read_file(folder.at / (name + ".obj"));
        out.object.assign(bytes.begin(), bytes.end());
    }
    return out;
}

constexpr const char* SIXTEEN = "times3  macro   what\n"
                                "        add     what, what\n"
                                "        add     what, bx\n"
                                "        endm\n"
                                "_TEXT   segment word public 'CODE'\n"
                                "        assume  cs:_TEXT\n"
                                "        public  _f\n"
                                "_f      proc    near\n"
                                "        push    bp\n"
                                "        mov     bp, sp\n"
                                "        mov     bx, [bp+4]\n"
                                "        mov     ax, bx\n"
                                "        times3  ax\n"
                                "        jmp     short done\n"
                                "        db      2 dup (90h)\n"
                                "done:   pop     bp\n"
                                "        ret\n"
                                "_f      endp\n"
                                "_TEXT   ends\n"
                                "        end\n";

CB_TEST("build_tools.the_assembler_makes_sixteen_bit_code", [] {
    const Folder folder("sixteen");
    const Assembled made = assembled(folder, SIXTEEN);
    CB_CHECK_EQ(made.run.err, "");
    CB_CHECK_EQ(made.run.exit_code, 0);
    CB_CHECK_EQ(code_of(made.object), "558BEC8B5E048BC303C003C3EB0290905DC3");
    bool has_public = false;
    for (const Record& r : records_of(made.object)) has_public |= r.kind == 0x90 && r.bytes.find("_f") != std::string_view::npos;
    CB_CHECK(has_public);
});

CB_TEST("build_tools.the_assembler_makes_thirty_two_bit_code", [] {
    const Folder folder("thirty_two");
    const Assembled made = assembled(folder, "        .386p\n"
                                             "_LTEXT  segment dword public use32 'CODE'\n"
                                             "        assume  cs:_LTEXT\n"
                                             "        mov     eax, cr0\n"
                                             "        movzx   ecx, byte ptr [eax+ecx*4+8]\n"
                                             "        int     20h\n"
                                             "        dw      1, 2\n"
                                             "        ret\n"
                                             "_LTEXT  ends\n"
                                             "        end\n");
    CB_CHECK_EQ(made.run.err, "");
    CB_CHECK_EQ(code_of(made.object), "0F20C00FB64C8808CD2001000200C3");
});

CB_TEST("build_tools.the_assembler_reads_what_is_included_and_defined", [] {
    const Folder folder("included");
    std::filesystem::create_directories(folder.at / "inc");
    fs::write_text(folder.at / "inc" / "value.inc", "VALUE   equ     55h\n");
    const Assembled made = assembled(folder, "        include value.inc\n"
                                             "DATA    segment\n"
                                             "ifdef   WANTED\n"
                                             "        db      VALUE, WANTED\n"
                                             "else\n"
                                             "        db      0\n"
                                             "endif\n"
                                             "DATA    ends\n"
                                             "        end\n",
                                     {"-i=inc", "-dWANTED=7"});
    CB_CHECK_EQ(made.run.err, "");
    CB_CHECK_EQ(code_of(made.object), "5507");
});

CB_TEST("build_tools.the_assembler_returns_the_number_of_errors", [] {
    const Folder folder("errors");
    fs::write_text(folder.at / "t.obj", "old");
    const Assembled made = assembled(folder, "_TEXT   segment\n        mov     ax, nowhere\n        mov     bx, nowhere2\n_TEXT   ends\n        end\n");
    CB_CHECK_EQ(made.run.exit_code, 2);
    CB_CHECK(made.run.err.find("t.asm(2): Error! E") != std::string::npos);
    CB_CHECK(made.run.err.find("t.asm(3): Error! E") != std::string::npos);
    CB_CHECK(!std::filesystem::exists(folder.at / "t.obj"));
    CB_CHECK(tools::assemble({"-q", "none.asm"}, folder.at).exit_code != 0);
    CB_CHECK(tools::assemble({"-q", "-nosuchoption", "t.asm"}, folder.at).exit_code != 0);
});

constexpr const char* HIGH_LEVEL = "        .386\n"
                                   "        .model  flat, stdcall\n"
                                   "point   struc\n"
                                   "across  dd      1\n"
                                   "down    dd      ?\n"
                                   "point   ends\n"
                                   "twice   macro   what:req, times:=<1>\n"
                                   "        rept    times\n"
                                   "        add     what, what\n"
                                   "        endm\n"
                                   "        endm\n"
                                   "sum     proto   a:dword, b:dword\n"
                                   "        .data\n"
                                   "here    point   <3, 4>\n"
                                   "        .code\n"
                                   "shown   proc    c uses esi edi, count:dword, where:ptr point\n"
                                   "        local   total:dword\n"
                                   "        mov     esi, where\n"
                                   "        mov     edi, (point ptr [esi]).down\n"
                                   "        .if     edi > 5 && count != 0\n"
                                   "        invoke  sum, edi, addr total\n"
                                   "        .elseif edi == 2\n"
                                   "        twice   edi, 2\n"
                                   "        .else\n"
                                   "        mov     edi, here.across\n"
                                   "        .endif\n"
                                   "        .while  edi\n"
                                   "        dec     edi\n"
                                   "        .endw\n"
                                   "        mov     eax, edi\n"
                                   "        ret\n"
                                   "shown   endp\n"
                                   "        end\n";

CB_TEST("build_tools.the_assembler_takes_what_ml_is_given", [] {
    const Folder folder("ml");
    fs::write_text(folder.at / "t.asm", HIGH_LEVEL);
    const tools::Run run = tools::assemble({"/nologo", "/c", "/Fomade.obj", "t.asm"}, folder.at);
    CB_CHECK_EQ(run.out, "");
    CB_CHECK_EQ(run.exit_code, 0);
    const Bytes bytes = fs::read_file(folder.at / "made.obj");
    const std::string code = code_of(std::string(bytes.begin(), bytes.end()));
    CB_CHECK(code.find("0300000004000000") != std::string::npos);
    CB_CHECK(code.find("558BEC83C4FC56578B750C8B7E0483FF057612837D0800740C8D45FC5057E800000000EB1183FF02750603FF03FFEB068B3D00000000EB014F0BFF75FB8BC75F5EC9C3") != std::string::npos);
});

CB_TEST("build_tools.the_assembler_says_errors_as_ml_does", [] {
    const Folder folder("ml_errors");
    fs::write_text(folder.at / "t.asm", "        .model  small\n        .code\n        mov     ax, nowhere\n        end\n");
    const tools::Run run = tools::assemble({"/nologo", "/c", "t.asm"}, folder.at);
    CB_CHECK_EQ(run.exit_code, 1);
    CB_CHECK(run.out.find("t.asm(3) : error A2006: ") != std::string::npos);
    CB_CHECK(!std::filesystem::exists(folder.at / "t.obj"));
    // (what it cannot do yet is refused)
    CB_CHECK(tools::assemble({"/nologo", "/Zi", "t.asm"}, folder.at).out.find("A1013") != std::string::npos);
});

// /Zi: the lines, and the debugger's records of variables, procedures and types.
CB_TEST("build_tools.the_assembler_tells_the_debugger_what_there_is", [] {
    const Folder folder("debugger");
    fs::write_text(folder.at / "i.inc", "        inc     eax\n");
    fs::write_text(folder.at / "t.asm", "        .386\n        .model  flat, stdcall\npair    struct\none     dw      ?\ntwo     dd      ?\npair    ends\n        .data\np       pair    <>\n        .code\n"
                                        "        nop\nf       proc    a:ptr pair\n        local   x:dword\n        mov     eax, a\ninclude i.inc\n        ret\nf       endp\n        end\n");
    const auto made = [&](std::vector<std::string> options) {
        options.insert(options.begin(), {"/nologo", "/c", "/Zi"});
        options.push_back("t.asm");
        CB_CHECK_EQ(tools::assemble(options, folder.at).out, "");
        const Bytes bytes = fs::read_file(folder.at / "t.obj");
        return std::string(bytes.begin(), bytes.end());
    };
    const std::string omf = made({});
    std::string kinds, lines, data;
    for (const Record& r : records_of(omf)) {
        if (r.kind == 0x80) kinds += std::string(r.bytes.substr(1)) + " ";
        if (r.kind == 0x94) lines += std::string(r.bytes.substr(2));
        if ((r.kind & ~1) == 0xA0) data += r.bytes.substr((r.kind & 1) != 0 ? 5 : 3);
    }
    CB_CHECK_EQ(kinds, "t.asm i.inc t.asm ");
    CB_CHECK_EQ(lines, std::string("\x0A\0\0\0\x0B\0\x01\0\x0D\0\x07\0\x01\0\x0A\0\x0F\0\x0B\0", 20));       // (the procedure's first bytes are its first line's)
    CB_CHECK(omf.find("$$SYMBOLS") != std::string::npos && omf.find("DEBTYP") != std::string::npos);
    const std::string coff = made({"/coff"});
    CB_CHECK(coff.find(".debug$S") != std::string::npos && coff.find(".debug$T") != std::string::npos);
    for (const std::string* const all : std::vector<const std::string*>{&data, &coff}) {
        const auto has = [&](std::string_view what) { CB_CHECK(all->find(what) != std::string::npos); };
        has(std::string_view("\0\x02\xFC\xFF\xFF\xFF\x22\0\x01x", 10));               // X: 4 below the frame, a dword
        has(std::string_view("\0\x02\x08\0\0\0", 6));                                 // A: 8 above
        has("\x01" "f");
        has(std::string_view("\x06\x04\x22\0\x03\0\x02\0\x03two", 12));                 // a member, its type and place
        has("\x04pair");
    }
});

// What has no type or a wrong one: PTR alone, a far address from a place of another size (the builds may), a procedure that no PROTO tells of yet.
CB_TEST("build_tools.the_assembler_wants_to_know_sizes", [] {
    const Folder folder("sizes");
    // The number of the error, or nothing; for a build, whether there is one.
    const auto said = [&](const std::string& line, bool is_for_builds = false) {
        fs::write_text(folder.at / "t.asm", "        .386\n        .model  flat, stdcall\nknown   proto   :dword\n        .data\nv       dd      1\n        .code\n        " + line + "\nlater   proc    x:dword\n        ret\nlater   endp\nknown   proc    x:dword\n        ret\nknown   endp\n        end\n");
        if (is_for_builds) return std::string(tools::assemble({"-zq", "-fo=t.obj", "t.asm"}, folder.at).exit_code != 0 ? "error" : "");
        const std::string out = tools::assemble({"/nologo", "/c", "t.asm"}, folder.at).out;
        const std::size_t at = out.find("error A");
        return at == std::string::npos ? out : out.substr(at + 7, 4);
    };
    for (const char* line : {"les bx, ptr [ebp+4]", "mov eax, ptr v", "lgdt ptr [ebx]", "mov al, byte ptr ptr v"}) {
        CB_CHECK_EQ(said(line), "2016");
        CB_CHECK_EQ(said(line, true), "error");
    }
    for (const char* line : {"les ebx, dword ptr [ebp]", "les ebx, v", "lss esp, qword ptr [ebp]"}) {
        CB_CHECK_EQ(said(line), "2022");
        CB_CHECK_EQ(said(line, true), "");
    }
    for (const char* line : {"les ebx, fword ptr [ebp]", "les bx, v", "les ebx, [ebp]", "invoke known, 1"}) CB_CHECK_EQ(said(line), "");
    CB_CHECK_EQ(said("invoke later, 1"), "2006");
});

// /FPi: each instruction of the coprocessor has a name of the emulator's library in a place to be filled in; those that do not wait have none.
CB_TEST("build_tools.the_assembler_marks_what_the_emulator_does_as_ml_does", [] {
    const Folder folder("emulator");
    fs::write_text(folder.at / "t.asm", "        .286\n        .model  small\n        .code\n        fld1\n        fld     qword ptr cs:[bx]\n        fwait\n        fninit\n"
                                        "        option  noemulator\n        fld1\n        end\n");
    CB_CHECK_EQ(tools::assemble({"/nologo", "/c", "/FPi", "t.asm"}, folder.at).exit_code, 0);
    const Bytes bytes = fs::read_file(folder.at / "t.obj");
    const std::string object(bytes.begin(), bytes.end());
    CB_CHECK_EQ(code_of(object), "9BD9E89B2EDD07909BDBE3D9E8");
    int marks = 0;
    for (const Record& r : records_of(object)) {
        if (r.kind == 0x8C) CB_CHECK(r.bytes.find("FIDRQQ") != std::string_view::npos);
        if (r.kind == 0x9C) marks += static_cast<int>(r.bytes.size() / 4);
    }
    CB_CHECK_EQ(marks, 4);
});

// /coff: the object for Windows NT's linkers.
CB_TEST("build_tools.the_assembler_makes_coff_objects", [] {
    const Folder folder("coff");
    fs::write_text(folder.at / "t.asm", "        .386\n        .model  flat, stdcall\nother   proto   :dword\n        includelib kernel32.lib\n        .data\n        dd      1\nplace   dd      offset place\n"
                                        "        .data?\nmore    dd      ?\n        .code\nstart:  mov     eax, more\n        invoke  other, 2\n        end     start\n");
    const tools::Run run = tools::assemble({"/nologo", "/c", "/coff", "t.asm"}, folder.at);
    CB_CHECK_EQ(run.exit_code, 0);
    const Bytes bytes = fs::read_file(folder.at / "t.obj");
    const auto number = [&](std::size_t at, unsigned size) {
        std::uint32_t n = 0;
        for (unsigned i = 0; i < size; ++i) n |= std::uint32_t{bytes.at(at + i)} << (8 * i);
        return n;
    };
    CB_CHECK_EQ(number(0, 2), 0x14CU);
    CB_CHECK_EQ(number(2, 2), 4U);          // .text, .data, .bss and what is said to the linker
    const std::string text(bytes.begin(), bytes.end());
    CB_CHECK_EQ(text.substr(20, 8), std::string(".text\0\0\0", 8));
    CB_CHECK_EQ(number(20 + 36, 4), 0x60300020U);
    CB_CHECK_EQ(number(20 + 32, 2), 2U);    // relocations: MORE and OTHER
    const std::size_t code = number(20 + 20, 4), relocations = number(20 + 24, 4);
    CB_CHECK_EQ(number(code, 1), 0xA1U);
    CB_CHECK_EQ(number(relocations + 8, 2), 6U);
    CB_CHECK_EQ(number(relocations + 18, 2), 0x14U);
    CB_CHECK_EQ(number(number(60 + 20, 4) + 4, 4), 4U);     // (PLACE is four bytes into its section)
    CB_CHECK(text.find("_other@4") != std::string::npos);
    CB_CHECK(text.find("-defaultlib:kernel32.lib -entry:start ") != std::string::npos);
    // Groups and segments' numbers are not in this format.
    fs::write_text(folder.at / "g.asm", "        .386\nA       segment use32\nA       ends\nG       group   A\n        end\n");
    CB_CHECK(tools::assemble({"/nologo", "/c", "/coff", "g.asm"}, folder.at).out.find("g.asm(4) : error A2214: ") != std::string::npos);
});

// The distance of two places is written as wide as the instruction, a number that is known as short as it goes.
CB_TEST("build_tools.the_assembler_writes_listings", [] {
    const Folder folder("listing");
    fs::write_text(folder.at / "i.inc", "five equ 5\n");
    fs::write_text(folder.at / "t.asm", "  title The title\n.386\n.model flat, stdcall\ninclude i.inc\ntwice macro what\n  nop\n  if what\n  push what\n  endif\nendm\n"
                                        "pair struct\none dw 7\ntwo db 3 dup (?)\npair ends\n.data\nv dd v, 1\n db 2 dup (1, 2)\np pair <>\n.code\nstart: mov eax, v\n"
                                        "twice five\nif 0\n never\nendif\nf proc uses ebx, a:dword\n mov eax, a\n ret\nf endp\n mov ax, es:[ebx]\nend start\n");
    const auto listed = [&](std::vector<std::string> options) {
        options.insert(options.begin(), {"/nologo", "/c", "/Fl"});
        options.push_back("t.asm");
        CB_CHECK_EQ(tools::assemble(options, folder.at).exit_code, 0);
        const Bytes bytes = fs::read_file(folder.at / "t.lst");
        std::string out;                    // (tabs as blanks)
        std::size_t column = 0;
        for (const auto b : bytes) {
            const char c = static_cast<char>(b);
            if (c == '\t') {
                out.append(8 - column % 8, ' ');
                column += 8 - column % 8;
            } else if (c != '\r') {
                out += c;
                column = c == '\n' ? 0 : column + 1;
            }
        }
        return out;
    };
    const auto has = [](const std::string& all, std::string_view what) {
        const bool is_there = all.find(what) != std::string::npos;
        if (!is_there) CB_CHECK_EQ(all, std::string(what));
    };
    const std::string plain = listed({});
    has(plain, "\nThe title                                                    Page 1 - 1\n");
    has(plain, "\n = 00000005                   C five equ 5\n");
    has(plain, "\n 00000005                       pair struct\n 00000000  0007                 one dw 7\n 00000002  00000003 [           two db 3 dup (?)\n            00\n           ]\n");
    has(plain, "\n 00000000 00000000 R            v dd v, 1\n           00000001\n 00000008  00000002 [            db 2 dup (1, 2)\n            01 02\n           ]\n");
    has(plain, "\n 00000000  A1 00000000 R        start: mov eax, v\n");
    has(plain, "                                twice five\n 00000005  90                1    nop\n 00000006  6A 05             1    push five\n");
    has(plain, "                                if 0\n                                endif\n");
    has(plain, "\n 0000000C  8B 45 08              mov eax, a\n                                 ret\n 00000014                       f endp\n 00000014  66| 26: 8B 03         mov ax, es:[ebx]\n");
    has(plain, "Symbols 2 - 1\n");
    has(plain, "\nf  . . . . . . . . . . . . . . .        P Near   00000008 _TEXT Length= 0000000C Public STDCALL\n  a  . . . . . . . . . . . . . .        DWord    bp + 00000008\n");
    has(plain, "           0 Warnings\n           0 Errors\n");
    const std::string all = listed({"/Sa", "/Sn", "/Stanother"});
    has(all, "\nanother  ");
    has(all, " never\n");
    has(all, "\n 00000008  55              *        push ebp\n");
    CB_CHECK(all.find("Symbols") == std::string::npos);
    // The place with `=`, given again.
    fs::write_text(folder.at / "t.asm", ".386\n.model flat\n.data\naa db 1\nx = $\nx = x + 2\ny equ $-aa\n dd x\nend\n");
    const std::string again = listed({});
    has(again, "\n 00000001 = 00000001            x = $\n = 00000003                     x = x + 2\n 00000001 = 00000001            y equ $-aa\n 00000001  00000003 R            dd x\n");
    // Errors stand under their lines; what cannot be shown is refused.
    fs::write_text(folder.at / "t.asm", ".386\n.model flat\n.code\nmov eax, nobody\nend\n");
    CB_CHECK_EQ(tools::assemble({"/nologo", "/c", "/Flother.txt", "t.asm"}, folder.at).exit_code, 1);
    has(fs::read_text(folder.at / "other.txt"), "mov eax, nobody\r\nt.asm(4) : error A2006: undefined symbol : nobody\r\n");
    CB_CHECK(tools::assemble({"/nologo", "/c", "/Fl", "/Sc", "t.asm"}, folder.at).out.find("A1013") != std::string::npos);
});

CB_TEST("build_tools.the_assembler_chooses_the_width_of_numbers_as_ml_does", [] {
    const Folder folder("widths");
    fs::write_text(folder.at / "t.asm", "        .386\nT       segment use32\none:    nop\n        nop\ntwo:\nfar_by  equ     two-one\nknown   equ     3\n"
                                        "        add     esi, far_by\n        add     esi, known\n        push    far_by\n        mov     eax, [esi+far_by]\nT       ends\n        end\n");
    CB_CHECK_EQ(tools::assemble({"/nologo", "/c", "t.asm"}, folder.at).exit_code, 0);
    const Bytes bytes = fs::read_file(folder.at / "t.obj");
    CB_CHECK_EQ(code_of(std::string(bytes.begin(), bytes.end())), "909081C60200000083C60368020000008B4602");
});

// WORD PTR and DWORD PTR say how much is pushed, and that the number is written whole.
CB_TEST("build_tools.the_assembler_pushes_as_much_as_is_said", [] {
    const Folder folder("pushes");
    const auto code = [&](std::string_view width) {
        fs::write_text(folder.at / "t.asm", "        .386\nT       segment " + std::string(width) + "\n        push    5\n        push    word ptr 5\n        push    dword ptr 5\n        push    word ptr -1\n"
                                            "        push    dword ptr -2+1\n        push    byte ptr -1\n        pushw   5\n        pushd   5\n        push    0FFFFFFFFh\nT       ends\n        end\n");
        CB_CHECK_EQ(tools::assemble({"/nologo", "/c", "t.asm"}, folder.at).exit_code, 0);
        const Bytes bytes = fs::read_file(folder.at / "t.obj");
        return code_of(std::string(bytes.begin(), bytes.end()));
    };
    CB_CHECK_EQ(code("use16"), "6A05" "680500" "666805000000" "68FFFF" "6668FFFFFFFF" "6AFF" "6A05" "666A05" "6AFF");
    CB_CHECK_EQ(code("use32"), "6A05" "66680500" "6805000000" "6668FFFF" "68FFFFFFFF" "6AFF" "666A05" "6A05" "6AFF");
});

// (each asked of ML 6.13 and of wasm; what both refuse is refused in both ways of calling)
CB_TEST("build_tools.the_assembler_counts_the_operands_of_strings_and_the_coprocessor", [] {
    const Folder folder("counts");
    const auto said = [&](std::string_view line, bool is_for_builds) {
        fs::write_text(folder.at / "t.asm", "        .386\n        .387\nD       segment use16\nb       db 0\nw       dw 0\nD       ends\nT       segment use16\n        assume cs:T, ds:D\n        " + std::string(line) + "\nT       ends\n        end\n");
        const tools::Run run = is_for_builds ? tools::assemble({"-zq", "-fo=t.obj", "t.asm"}, folder.at) : tools::assemble({"/nologo", "/c", "t.asm"}, folder.at);
        const std::string output = run.out + run.err;
        const std::size_t at = output.find(is_for_builds ? " E2" : " A2");
        return run.exit_code == 0 ? std::string() : at == std::string::npos ? output : output.substr(at + 2, 4);
    };
    struct Case {
        std::string_view line, as_ml, for_builds;
    };
    for (const Case& c : std::initializer_list<Case>{
             {"lodsw ax, word ptr es:[si]", "2141", "2141"}, {"lods ax, word ptr es:[si]", "2008", "2008"}, {"lodsw word ptr es:[si]", "", ""}, {"lods word ptr es:[si]", "", ""}, {"stos ax", "2070", "2070"},
             {"lodsw byte ptr [si]", "2070", ""}, {"movs word ptr es:[di]", "2008", "2008"}, {"movs byte ptr es:[di], word ptr [si]", "2070", ""}, {"rep movs w, w", "", ""}, {"ins byte ptr es:[di], ax", "2070", ""},
             {"outs dx, byte ptr [si]", "", ""}, {"xlat ax", "2150", "2150"}, {"xlat es:[bx]", "", ""}, {"fmul st(5)", "2152", "2152"}, {"fadd st(1)", "2152", "2152"}, {"fdivr st", "2152", "2152"},
             {"faddp st(1)", "2152", "2152"}, {"faddp", "2152", ""}, {"fadd", "", ""}, {"fadd st(1), st", "", ""}, {"fmulp st(1), st", "", ""}, {"fcom st(1)", "", ""}, {"fcom st, st(1)", "2152", "2152"},
             {"fxch st, st(1)", "2152", "2152"}, {"fxch st(2)", "", ""}, {"fmul dword ptr [bx]", "", ""}}) {
        CB_CHECK_EQ(std::string(c.line) + ": " + said(c.line, false), std::string(c.line) + ": " + std::string(c.as_ml));
        CB_CHECK_EQ(std::string(c.line) + " (for builds): " + said(c.line, true), std::string(c.line) + " (for builds): " + std::string(c.for_builds));
    }
});

// A source written for wasm: a negative number without a size is one of 32 bits, in 16-bit code too.
CB_TEST("build_tools.the_assembler_for_builds_pushes_negative_numbers_as_wasm_does", [] {
    const Folder folder("pushes_for_builds");
    const auto code = [&](std::string_view processor) {
        fs::write_text(folder.at / "t.asm", "        " + std::string(processor) + "\nT       segment use16\n        push    -1\n        push    -300\n        push    word ptr -1\n        pushw   -1\n        push    0FFFFh\n        push    5\nT       ends\n        end\n");
        CB_CHECK_EQ(tools::assemble({"-zq", "-fo=t.obj", "t.asm"}, folder.at).exit_code, 0);
        const Bytes bytes = fs::read_file(folder.at / "t.obj");
        return code_of(std::string(bytes.begin(), bytes.end()));
    };
    CB_CHECK_EQ(code(".386"), "666AFF" "6668D4FEFFFF" "68FFFF" "6AFF" "6AFF" "6A05");
    CB_CHECK_EQ(code(".286"), "6AFF" "68D4FE" "68FFFF" "6AFF" "6AFF" "6A05");
});

// Many runs at once, some with errors between them: each writes what the first, alone, wrote.
// ML goes on at 0 without a word where ORG leads beyond the segment; we say what it says of data there.
// The distance to another segment as a number, in a driver: a jump is written for its fix-up, and its first byte
// is written over. In the first pass the jump is short, and ORG goes below 0 for that pass only.
CB_TEST("build_tools.org_back_over_a_jump_to_another_segment", [] {
    const Folder folder("back_over");
    const auto source = [](const std::string& text) {
        return ".386p\n.model flat\nS1 segment dword public flat 'A'\nnop\n" + text + "S1 ends\nS2 segment dword public flat 'B'\nnop\nL2: nop\nS2 ends\nS3 segment dword public use16 'C'\nL3: nop\nS3 ends\nend\n";
    };
    const auto data_of = [&](const std::string& text) {
        std::string out;
        const std::string object = assembled(folder, source(text)).object;
        for (const Record& r : records_of(object))
            if (r.kind == 0xA1 || r.kind == 0xA0) { out = std::string(r.bytes); break; }
        return out;
    };
    for (const char* const jump : {"jmp L2", "jmp near ptr L2"})
        CB_CHECK(data_of("db 3Dh\norg $ - 1\n" + std::string(jump) + "\norg $ - 5\ndb 3Dh\norg $ + 4\nnop\n").find(std::string("\x90\x3D", 2)) != std::string::npos);
    // What stays below 0 cannot be written.
    fs::write_text(folder.at / "m.asm", source("org $ - 9\nnop\n"));
    const tools::Run made = tools::assemble({"/nologo", "/c", "m.asm"}, folder.at);
    CB_CHECK_EQ(made.exit_code, 1);
    CB_CHECK(made.out.find("A1004") != std::string::npos);
});

// DD of a place: its offset in a segment of 32 bits, a far address in one of 16, whatever the place lies in.
CB_TEST("build_tools.dd_of_a_place_goes_by_the_segment_it_stands_in", [] {
    const Folder folder("dd_place");
    const auto kind_of = [&](const std::string& here, const std::string& there) {
        const std::string object = assembled(folder, ".386p\nS1 segment dword public " + here + " 'A'\ndd L2\nS1 ends\nS2 segment dword public " + there + " 'B'\nL2: nop\nS2 ends\nend\n").object;
        for (const Record& r : records_of(object))
            if (r.kind == 0x9C || r.kind == 0x9D) return (static_cast<unsigned char>(r.bytes[0]) >> 2) & 15;
        return -1;
    };
    for (const char* const there : {"use16", "use32"}) {
        const int narrow = kind_of("use16", there);
        const int wide = kind_of("use32", there);
        CB_CHECK_EQ(narrow, 3);
        CB_CHECK_EQ(wide, 9);
    }
});

// Of two registers ML takes the second for the base, unless a scale says which the index is, *1 too.
CB_TEST("build_tools.a_written_scale_of_one_names_the_index", [] {
    const Folder folder("scale_one");
    const auto code_of = [&](const std::string& address) {
        fs::write_text(folder.at / "m.asm", ".386\n_TEXT segment use32\nlea edi, " + address + "\n_TEXT ends\nend\n");
        if (tools::assemble({"/nologo", "/c", "m.asm"}, folder.at).exit_code != 0) return std::string("refused");
        const std::string object = fs::read_text(folder.at / "m.obj");
        for (const Record& r : records_of(object))
            if (r.kind == 0xA0) return std::string(r.bytes.substr(3));
        return std::string();
    };
    CB_CHECK_EQ(code_of("[esi+eax]"), std::string("\x8D\x3C\x30"));
    for (const char* const address : {"[esi+eax*1]", "[esi][eax*1]", "[eax*1+esi]"}) CB_CHECK_EQ(code_of(address), std::string("\x8D\x3C\x06"));
    for (const char* const address : {"[esi*1+eax*1]", "[eax+esp*1]"}) CB_CHECK_EQ(code_of(address), std::string("refused"));
});

CB_TEST("build_tools.a_16_bit_segment_of_more_than_64_kb", [] {
    const Folder folder("beyond");
    const auto source = [](const std::string& text) { return ".386\n_TEXT segment para public use16 'CODE'\nassume cs:_TEXT\n" + text + "_TEXT ends\nend\n"; };
    const auto as_ml = [&](const std::string& text) {
        fs::write_text(folder.at / "m.asm", source(text));
        return tools::assemble({"/nologo", "/c", "m.asm"}, folder.at);
    };
    for (const char* const text : {"org 10020h\nnop\n", "org 0FFF0h\nnop\norg $+20h\nnop\n", "org 0FFFFh\nmov al, 1\n", "db 0C000h dup (1)\ndb 0C000h dup (2)\n", "org 10000h\nnop\n"}) {
        const tools::Run made = as_ml(text);
        CB_CHECK_EQ(made.exit_code, 1);
        CB_CHECK(made.out.find("error A2103: segment exceeds 64K limit : _TEXT") != std::string::npos);
    }
    for (const char* const text : {"org 0FFFFh\nnop\n", "org 10000h\n", "org -1\nnop\n"}) CB_CHECK_EQ(as_ml(text).exit_code, 0);
    // For builds, as wasm: from there on the records have places of 32 bits.
    const std::string object = assembled(folder, source("nop\norg 10020h\nl1: nop\npublic l1\nmov ax, offset l1\n")).object;
    std::string wide;
    for (const Record& r : records_of(object))
        if (r.kind == 0xA1 || r.kind == 0x91) wide += std::string(r.bytes) + "|";
    CB_CHECK_EQ(wide, std::string("\x00\x01\x02l1\x20\x00\x01\x00\x00|\x01\x20\x00\x01\x00\x90\xB8\x20\x00|", 21));
});

// DOSSEG asks the linker for the order of a DOS program; the record stands at the beginning, wherever the word does.
CB_TEST("build_tools.dosseg_is_in_the_object", [] {
    const Folder folder("dosseg");
    const std::string text = "_TEXT segment word public 'CODE'\nassume cs:_TEXT\nnop\n_TEXT ends\n";
    const auto orders = [&](const std::string& source) {
        std::vector<std::size_t> at;
        const std::string object = assembled(folder, source + "end\n").object;
        const std::vector<Record> records = records_of(object);
        for (std::size_t i = 0; i < records.size(); ++i)
            if (records[i].kind == 0x88 && records[i].bytes == "\x80\x9E") at.push_back(i);
        return at;
    };
    CB_CHECK(orders(text).empty());
    CB_CHECK(orders("dosseg\n" + text) == orders(text + ".DOSSEG\n"));
    CB_CHECK_EQ(orders(text + "dosseg\ndosseg\n").size(), std::size_t{1});
});

// (this went on for ever, with more memory at each turn)
CB_TEST("build_tools.code_that_org_writes_over_stands_once", [] {
    const Folder folder("over");
    const std::string head = ".386\n_TEXT segment para public use16 'CODE'\nassume cs:_TEXT\nx1 dw 0\n", tail = "_TEXT ends\nend\n";
    const std::string object = assembled(folder, head + "org 10h\nmov ax, offset x1\norg 11h\nnop\norg 0Fh\nmov bx, offset x1\nmov cx, offset x1\n" + tail).object;
    CB_CHECK_EQ(code_of(object), "0000BB0000B90000");
    std::size_t places = 0;
    for (const Record& r : records_of(object))
        if (r.kind == 0x9C) places += r.bytes.size();
    CB_CHECK_EQ(places, std::size_t{8});            // two, of 4 bytes each
    // Many instructions far from each other: the object grows with their number.
    std::string many = head;
    for (int i = 1; i <= 5000; ++i) many += "org " + std::to_string(32 * i) + "\nmov ax, offset x1\n";
    CB_CHECK_EQ(code_of(assembled(folder, many + tail).object).size(), std::size_t{4 + 5000 * 6});
});

CB_TEST("build_tools.assemblers_at_the_same_time_write_what_one_alone_writes", [] {
    const Folder folder("same");
    const std::string alone = assembled(folder, SIXTEEN).object;
    CB_CHECK(!alone.empty());
    std::atomic<int> same{0};
    {
        std::vector<std::jthread> threads;
        for (int t = 0; t < 8; ++t)
            threads.emplace_back([&, t] {
                for (int i = 0; i < 10; ++i) {
                    const std::string name = std::to_string(t) + ".obj";
                    if (i % 3 == 1) tools::assemble({"-q", "none.asm"}, folder.at);
                    if (tools::assemble({"-q", "-fo=" + name, "t.asm"}, folder.at).exit_code != 0) continue;
                    const Bytes bytes = fs::read_file(folder.at / name);
                    same += std::string(bytes.begin(), bytes.end()) == alone;
                }
            });
    }
    CB_CHECK_EQ(same.load(), 80);
});

// What ML says to a 16-bit code segment with these lines: the code and then the public names with their places, or the first error.
std::string said_to(const Folder& folder, const std::string& lines, std::vector<std::string> options = {"/nologo", "/c"}) {
    fs::write_text(folder.at / "t.asm", "        .386\n_TEXT   segment word public use16 'CODE'\n        assume  cs:_TEXT\n" + lines + "_TEXT   ends\n        end\n");
    options.push_back("t.asm");
    const tools::Run run = tools::assemble(options, folder.at);
    if (run.exit_code != 0) {
        const std::size_t at = run.out.find("error A");
        return at == std::string::npos ? run.out : run.out.substr(at + 6, run.out.find_first_of("\r\n", at) - at - 6);
    }
    const Bytes bytes = fs::read_file(folder.at / "t.obj");
    const std::string object(bytes.begin(), bytes.end());
    std::string out = code_of(object);
    for (const Record& r : records_of(object)) {
        if (r.kind != 0x90) continue;
        for (std::size_t at = 2; at < r.bytes.size();) {
            const std::size_t length = static_cast<unsigned char>(r.bytes[at]);
            out += " " + std::string(r.bytes.substr(at + 1, length)) + "@" + std::to_string(static_cast<unsigned char>(r.bytes[at + 1 + length]));
            at += length + 4;
        }
    }
    return out;
}

// (here and in the next three: each asked of ML 6.13)
CB_TEST("build_tools.the_assembler_takes_a_procedure_within_another", [] {
    const Folder folder("nested");
    CB_CHECK_EQ(said_to(folder, "a proc\n nop\nb proc\n inc ax\n ret\nb endp\n ret\na endp\n"), "9040C3C3 a@0 b@1");
    CB_CHECK_EQ(said_to(folder, "a proc far\nb proc near\nd proc far\n ret\nd endp\n ret\nb endp\n ret\na endp\n"), "CBC3CB a@0 b@0 d@0");       // each returns its own way
    CB_CHECK_EQ(said_to(folder, "a proc\n call b\nb proc\n ret\nb endp\n ret\na endp\nz proc\n call b\n ret\nz endp\n"), "E80000C3C3E8FBFFC3 a@0 b@3 z@5");
    CB_CHECK_EQ(said_to(folder, "a proc\nx: nop\nb proc\nx: nop\n jmp x\nb endp\n jmp x\na endp\n"), "9090EBFDEBFA a@0 b@1");   // each has its own labels
    CB_CHECK_EQ(said_to(folder, "a proc\nx: nop\nb proc\n jmp x\nb endp\na endp\n"), "A2006: undefined symbol : x");
    CB_CHECK_EQ(said_to(folder, "a proc\nb proc\nx: nop\nb endp\n jmp x\na endp\n"), "A2006: undefined symbol : x");
    CB_CHECK_EQ(said_to(folder, "a proc\nb proc\nx:: nop\nb endp\n jmp x\na endp\n jmp x\n"), "90EBFDEBFB a@0 b@0");
    // Neither may have anything to save or to make room for.
    for (const std::string both : {"a proc uses di\nb proc\n ret\nb endp\n ret\na endp\n", "a proc\nb proc uses si\n ret\nb endp\n ret\na endp\n", "a proc c x:word\nb proc\n ret\nb endp\n ret\na endp\n",
                                   "a proc\nb proc c x:word\n mov ax, x\n ret\nb endp\n ret\na endp\n", "a proc\n local y:word\nb proc\n ret\nb endp\n ret\na endp\n"}) {
        CB_CHECK_EQ(said_to(folder, both), "A2144: cannot nest procedures");
        const std::string all = tools::assemble({"/nologo", "/c", "t.asm"}, folder.at).out;
        CB_CHECK_EQ(all.find("error A"), all.rfind("error A"));       // ... and that is all that is said
    }
    CB_CHECK_EQ(said_to(folder, "a proc\nb proc\n local y:word\n ret\nb endp\na endp\n"), "A2012: PROC, MACRO, or macro repeat directive must precede LOCAL");
    CB_CHECK_EQ(said_to(folder, "a proc\nb proc\n nop\na endp\nb endp\n"), "A1010: unmatched block nesting : a");
    CB_CHECK_EQ(said_to(folder, "a proc\nb proc\n nop\nb endp\n"), "A1010: unmatched block nesting : a");
});

CB_TEST("build_tools.the_assembler_knows_who_sees_a_label_of_a_procedure", [] {
    const Folder folder("scopes");
    const std::string one = "a proc\nx: nop\na endp\n", two = one + "b proc\nx: nop\nb endp\n";
    CB_CHECK_EQ(said_to(folder, one + " jmp x\n"), "A2006: undefined symbol : x");
    CB_CHECK_EQ(said_to(folder, "a proc\nx:: nop\na endp\n jmp x\n"), "90EBFD a@0");
    CB_CHECK_EQ(said_to(folder, "option noscoped\n" + one + " jmp x\n"), "90EBFD a@0");
    CB_CHECK_EQ(said_to(folder, two), "9090 a@0 b@1");
    CB_CHECK_EQ(said_to(folder, "option noscoped\n" + two), "A2005: symbol redefinition : x");
    CB_CHECK_EQ(said_to(folder, "x: nop\n" + one), "A2005: symbol redefinition : x");            // (known already; the other way round both may be)
    CB_CHECK_EQ(said_to(folder, one + "x: nop\n jmp x\n"), "9090EBFD a@0");
    // As MASM 5.1 had it: such labels are known everywhere, and a procedure is public only when it is said, in capitals.
    CB_CHECK_EQ(said_to(folder, "option m510\n" + one + "b proc public\n jmp x\nb endp\n"), "90EBFD B@1");
    CB_CHECK_EQ(said_to(folder, one + "b proc public\n jmp x\nb endp\n", {"/nologo", "/c", "/Zm"}), "90EBFD B@1");
    CB_CHECK_EQ(said_to(folder, "b proc public\nb endp\n", {"/nologo", "/c", "/Zm", "/Cx"}), " b@0");
    CB_CHECK_EQ(said_to(folder, "option m510\noption nom510\n" + one + " jmp x\n"), "A2006: undefined symbol : x");
});

CB_TEST("build_tools.the_assembler_knows_when_case_makes_another_name", [] {
    const Folder folder("letters");
    const std::string mixed = "public Abc\nABC: nop\n jmp aBC\n";
    for (const auto& [with, option, said] : {std::tuple{"/Cx", "", "90EBFD Abc@0"}, {"/Cu", "", "90EBFD ABC@0"}, {"/Cp", "option casemap:notpublic\n", "90EBFD Abc@0"}, {"/Cx", "option casemap:all\n", "90EBFD ABC@0"}})
        CB_CHECK_EQ(said_to(folder, option + mixed, {"/nologo", "/c", with}), said);
    for (const auto& [with, option] : {std::pair{"/Cp", ""}, {"/Cu", "option casemap:none\n"}})
        CB_CHECK(said_to(folder, option + mixed, {"/nologo", "/c", with}).starts_with("A2006: undefined symbol"));
    CB_CHECK_EQ(said_to(folder, "option casemap:some\n"), "A2008: syntax error : some");
    // What was known before OPTION CASEMAP is known behind it too.
    CB_CHECK_EQ(said_to(folder, "Abc: nop\noption casemap:none\nabc: nop\n jmp Abc\n jmp abc\n"), "9090EBFCEBFB");
    CB_CHECK_EQ(said_to(folder, "Abc: nop\noption casemap:none\nabc: nop\n jmp abc\noption casemap:notpublic\n jmp Abc\n"), "9090EBFDEBFB");
    CB_CHECK_EQ(said_to(folder, "V_A equ 5\noption casemap:none\n mov ax, v_a\n"), "A2006: undefined symbol : v_a");
    CB_CHECK_EQ(said_to(folder, "option casemap:none\nXy = 1\noption casemap:all\nxY = xy + 1\n dw XY\n"), "0200");
    CB_CHECK_EQ(said_to(folder, "abc: nop\nAbc: nop\noption casemap:all\n jmp Abc\n jmp abc\n", {"/nologo", "/c", "/Cp"}), "9090EBFDEBFB");     // (the last of them)
    // With /Cp it goes for the parts of structures, the parameters of macros and what ENDP names as well.
    const std::vector<std::string> kept{"/nologo", "/c", "/Cp"};
    CB_CHECK_EQ(said_to(folder, "St1 struc\nAa dw 1\naA dw 2\nSt1 ends\n mov ax, [bx].St1.aA\n", kept), "8B4702");
    CB_CHECK_EQ(said_to(folder, "St1 struc\nAa dw 1\nSt1 ends\nv St1 <2>\n mov ax, v.Aa\n", kept), "02002EA10000");
    CB_CHECK_EQ(said_to(folder, "m1 macro Ab\n dw ab\nendm\nab = 3\n m1 7\n", kept), "0300");
    CB_CHECK_EQ(said_to(folder, "MyP proc\nMYP endp\n", kept), "A1010: unmatched block nesting : MYP");
    // Who says how the others read it: EXTERNDEF and PROTO before PROC, PROC before PUBLIC, PUBLIC before the label.
    CB_CHECK_EQ(said_to(folder, "abC: nop\npublic ABc, aBC\n"), "90 ABc@0");
    CB_CHECK_EQ(said_to(folder, "public ABc\nabC proc\nabC endp\n"), " abC@0");
    CB_CHECK_EQ(said_to(folder, "ABc proto near\nabC proc near\nabC endp\n"), " ABc@0");
    CB_CHECK_EQ(said_to(folder, "abC: nop\nexterndef ABc:near\n"), "90 abC@0");
});

CB_TEST("build_tools.the_assembler_ends_a_frame_as_ml_does", [] {
    const Folder folder("frames");
    // (with another processor before the segment; said_to says .386, and a segment of 16 bits)
    const auto ended = [&](const std::string& processor, bool has_local) {
        return said_to(folder, processor + "\na proc c x:word\n" + (has_local ? " local y:word\n" : "") + " ret\na endp\n");
    };
    for (const std::string processor : {".186", ".386", ".386p", ".486"}) {
        CB_CHECK_EQ(ended(processor, false), "558BEC5DC3 _a@0");
        CB_CHECK_EQ(ended(processor, true), "558BEC83C4FE8BE55DC3 _a@0");
    }
    for (const std::string processor : {".286", ".586"}) {
        CB_CHECK_EQ(ended(processor, false), "558BECC9C3 _a@0");
        CB_CHECK_EQ(ended(processor, true), "558BEC83C4FEC9C3 _a@0");
    }
    // In a segment of 32 bits it is always LEAVE, with .MODEL and without.
    for (const std::string head : {".model small\n.code\n", ".model flat\n.code\n"}) {
        fs::write_text(folder.at / "t.asm", ".386\n" + head + "a proc c x:dword\n local y:dword\n ret\na endp\nend\n");
        CB_CHECK_EQ(tools::assemble({"/nologo", "/c", "t.asm"}, folder.at).exit_code, 0);
        const Bytes bytes = fs::read_file(folder.at / "t.obj");
        CB_CHECK_EQ(code_of(std::string(bytes.begin(), bytes.end())), "558BEC83C4FCC9C3");
    }
});

// What `source` becomes: the first byte of each segment's record (its alignment, how it is combined, its width) and the code; or the first error.
std::string made_of(const Folder& folder, const std::string& source) {
    fs::write_text(folder.at / "t.asm", source + "end\n");
    const tools::Run run = tools::assemble({"/nologo", "/c", "t.asm"}, folder.at);
    if (run.exit_code != 0) {
        const std::size_t at = run.out.find("error A");
        return at == std::string::npos ? run.out : run.out.substr(at + 6, run.out.find_first_of("\r\n", at) - at - 6);
    }
    const Bytes bytes = fs::read_file(folder.at / "t.obj");
    const std::string object(bytes.begin(), bytes.end());
    std::string out;
    for (const Record& r : records_of(object))
        if ((r.kind & ~1) == 0x98) out += std::format("{:02X} ", static_cast<unsigned char>(r.bytes[0]));
    return out + code_of(object);
}

CB_TEST("build_tools.the_assembler_aligns_the_segments_of_a_model_as_ml_does", [] {
    const Folder folder("alignments");
    const std::string four = ".code\n.data\n.fardata\n db 1\n.stack 2\n";
    CB_CHECK_EQ(made_of(folder, ".286\n.model small\n" + four), "48 48 60 74 01");
    CB_CHECK_EQ(made_of(folder, ".386\n.model small\n" + four), "A9 A9 A1 B5 01");
    for (const std::string processor : {".486", ".486p", ".586", ".686"}) {
        CB_CHECK_EQ(made_of(folder, processor + "\n.model small\n" + four), "69 69 61 75 01");
        CB_CHECK_EQ(made_of(folder, processor + "\n.model flat\n.code\n.stack 2\n"), "69 69 75 ");
    }
    // The processor at .MODEL counts.
    CB_CHECK_EQ(made_of(folder, ".model small\n.486\n" + four), "48 48 60 74 01");
    CB_CHECK_EQ(made_of(folder, ".386\n.model small\n.486\n" + four), "A9 A9 A1 B5 01");
    CB_CHECK_EQ(made_of(folder, ".486\n.model small\n.386\n" + four), "69 69 61 75 01");
    CB_CHECK_EQ(made_of(folder, "option segment:use16\n.486\n.model small\n" + four), "48 48 60 74 01");
});

CB_TEST("build_tools.the_assembler_makes_a_wide_frame_for_a_processor_named_later", [] {
    const Folder folder("later");
    for (const std::string processor : {".8086", ".186", ".286"}) {
        const std::string head = ".386\n.model small\n" + processor + "\n.code\n";
        CB_CHECK_EQ(made_of(folder, head + "a proc c x:word\n ret\na endp\n"), "A9 A9 558BECC9C3");
        CB_CHECK_EQ(made_of(folder, head + "a proc c x:word\n local y[300]:byte\n nop\n ret\na endp\n"), "A9 A9 558BEC81C4D4FEFFFF90C9C3");
        // What needs the 386 elsewhere is refused.
        for (const std::string refused : {"a proc uses si\n ret\na endp\n", " push ax\n", " mov ax, 1\n"}) CB_CHECK_EQ(made_of(folder, head + refused), "A2087: instruction form requires 80386/486");
        CB_CHECK_EQ(made_of(folder, head + " push esi\n").substr(0, 5), "A2085");
    }
});

CB_TEST("build_tools.the_assembler_names_the_faults_of_sizes_as_ml_does", [] {
    const Folder folder("faults_of_sizes");
    for (const std::string asked : {"size", "sizeof", "length", "lengthof"}) {
        CB_CHECK_EQ(said_to(folder, " mov ax, " + asked + " 5\n"), "A2009: syntax error in expression");
        CB_CHECK_EQ(said_to(folder, " mov ax, " + asked + " [bx]\n"), "A2081: missing operand after unary operator");
    }
    CB_CHECK_EQ(made_of(folder, ".386\nr1 record f1:33\n"), "A2089: too many bits in RECORD : f1");
    CB_CHECK_EQ(made_of(folder, ".386\nr1 record f1:20, f2:20\n"), "A2089: too many bits in RECORD : r1");
    CB_CHECK_EQ(made_of(folder, ".386\nr1 record f1:0\n"), "A2172: too few bits in RECORD : f1");
});

CB_TEST("build_tools.the_assembler_says_what_a_procedure_may_not", [] {
    const Folder folder("refusals");
    // LOCAL stands before the first instruction and the first label; data and what makes nothing may come before it.
    for (const std::string before : {" nop\n", "x:\n", "@@:\n", ".if ax\n.endif\n"})
        CB_CHECK_EQ(said_to(folder, "a proc\n" + before + " local y:word\n ret\na endp\n"), "A2012: PROC, MACRO, or macro repeat directive must precede LOCAL");
    CB_CHECK_EQ(said_to(folder, " local y:word\n"), "A2012: PROC, MACRO, or macro repeat directive must precede LOCAL");
    CB_CHECK_EQ(said_to(folder, "a proc\n db 1\n local y:word\n local z:word\n ret\na endp\n"), "01558BEC83C4FC8BE55DC3 a@0");
    // PUBLIC
    for (const std::string both : {"a proc private\na endp\npublic a\n", "public a\na proc private\na endp\n"}) CB_CHECK_EQ(said_to(folder, both), "A2203: cannot declare scoped code label as PUBLIC : a");
    CB_CHECK_EQ(said_to(folder, "option proc:private\na proc\na endp\npublic a\n"), " a@0");
    CB_CHECK_EQ(said_to(folder, "externdef a:near\na proc private\na endp\n"), " a@0");
    CB_CHECK_EQ(said_to(folder, "a proc\npublic x\nx: nop\na endp\n"), "A2203: cannot declare scoped code label as PUBLIC : x");
    CB_CHECK_EQ(said_to(folder, "a proc c x:word\npublic x\n ret\na endp\n"), "A2014: cannot define as public or external : x");
    CB_CHECK_EQ(said_to(folder, "m1 macro\nendm\npublic m1\n"), "A2014: cannot define as public or external : m1");
});

CB_TEST("build_tools.the_assembler_tells_the_size_of_a_procedure_as_its_distance", [] {
    const Folder folder("sizes");
    CB_CHECK_EQ(said_to(folder, "a proc near\n nop\na endp\n dw length a, size a, type a\n"), "90010002FF02FF a@0");
    CB_CHECK_EQ(said_to(folder, "a proc far\n nop\na endp\n dw length a, size a, type a\n"), "90010005FF05FF a@0");
    CB_CHECK_EQ(said_to(folder, "x: nop\nextern q:far\n dw size x, size q\n"), "9002FF05FF");
    for (const std::string asked : {"sizeof", "lengthof"}) CB_CHECK_EQ(said_to(folder, "x: nop\n dw " + asked + " x\n"), "A2143: expected data label");
    CB_CHECK_EQ(said_to(folder, "x: nop\nz db 1\nextern q:near, r:byte\n dw opattr x, opattr z, opattr q, opattr r\n"), "900125002A00A500AA00");
});

// The code of one line in a source, as ML makes it, or as our builds ask for it.
std::string code_of_line(const Folder& folder, const std::string& before, const std::string& line, bool is_for_builds = false) {
    const std::string source = before + "\n " + line + "\nT ends\nend\n";
    if (is_for_builds) return code_of(assembled(folder, source).object);
    fs::write_text(folder.at / "t.asm", source);
    if (tools::assemble({"/nologo", "/c", "t.asm"}, folder.at).exit_code != 0) return "refused";
    const Bytes bytes = fs::read_file(folder.at / "t.obj");
    return code_of(std::string(bytes.begin(), bytes.end()));
}

// A place that is a number alone: ML takes the width of the segment its register is assumed to hold, or that of a segment that says none. With .386 in front of
// the first segment that is 32 bits, in a segment of 16 as well. Our builds' way takes the segment's own. (Bytes of ML 6.13.)
CB_TEST("build_tools.the_assembler_addresses_a_number_as_wide_as_ml_does", [] {
    const Folder folder("numbers");
    const auto code = [&](const std::string& before, const std::string& line) { return code_of_line(folder, before, line); };
    const std::string wide = ".386\nT segment use16 'CODE'\nassume cs:T, ds:nothing";
    CB_CHECK_EQ(code(wide, "mov ax, ds:[5]"), "67A105000000");
    CB_CHECK_EQ(code(wide, "push word ptr es:[40h]"), "6726FF3540000000");
    CB_CHECK_EQ(code(wide, "mov ax, cs:[5]"), "2EA10500");
    CB_CHECK_EQ(code(wide, "mov ax, ds:[5][bx]"), "8B4705");
    CB_CHECK_EQ(code_of_line(folder, wide, "mov ax, ds:[5]", true), "A10500");
    CB_CHECK_EQ(code("T segment 'CODE'\nassume cs:T\n.386", "mov ax, ds:[5]"), "A10500");
    CB_CHECK_EQ(code("T segment use16 'CODE'\n.386\nT ends\nT segment", "mov ax, ds:[12345h]"), "A14523");
    CB_CHECK_EQ(code(".386\noption segment:use16\nT segment 'CODE'", "mov ax, ds:[5]"), "A10500");
    CB_CHECK_EQ(code(".386\noption segment:use16\nT segment use32 'CODE'", "mov ax, ds:[5]"), "6766A10500");
});

// CMP AX, WORD PTR 2 has the whole word, and ST with itself the form with its result in ST. (Bytes of ML 6.13.)
CB_TEST("build_tools.the_assembler_chooses_between_two_forms_as_ml_does", [] {
    const Folder folder("forms");
    const auto code = [&](const std::string& line) { return code_of_line(folder, ".286\nT segment 'CODE'", line); };
    CB_CHECK_EQ(code("cmp ax, word ptr 2"), "3D0200");
    CB_CHECK_EQ(code("cmp ax, 2"), "83F802");
    CB_CHECK_EQ(code("sub cx, word ptr [0]"), "81E90000");
    CB_CHECK_EQ(code("imul ax, bx, word ptr 2"), "69C30200");
    CB_CHECK_EQ(code("cmp byte ptr [bx], byte ptr 1"), "803F01");
    CB_CHECK_EQ(code("fmul st(0), st(0)"), "D8C8");
    CB_CHECK_EQ(code("fsub st, st"), "D8E0");
    CB_CHECK_EQ(code("fdivr st(0), st"), "D8F8");
    CB_CHECK_EQ(code("fmul st(1), st"), "DCC9");
    CB_CHECK_EQ(code_of_line(folder, ".286\nT segment 'CODE'", "fmul st(0), st(0)", true), "DCC8");
});

// A driver's source is assembled with names that are the same whatever their case, and labels that everyone sees; other builds keep both apart.
CB_TEST("build_tools.the_assembler_has_a_way_for_drivers", [] {
    const Folder folder("drivers");
    const std::string source = "        .386p\nMADE_ID equ 7\nnumbered macro who\n        dd who&_Id\nendm\nL segment dword public use32 'LCODE'\npublic Entry\n        numbered Made\nouter proc near\n"
                               "entry proc near\n        jz away\n        ret\nentry endp\nouter endp\nnext proc near\naway:   ret\nnext endp\nL ends\n        end\n";
    const Assembled as_driver = assembled(folder, source, {"-cx", "-noscoped"});
    CB_CHECK_EQ(as_driver.run.err, "");
    CB_CHECK_EQ(code_of(as_driver.object), "07000000" "7401C3C3");
    CB_CHECK(as_driver.object.find("entry") != std::string::npos);
    CB_CHECK(assembled(folder, source).run.exit_code != 0);
});

}  // namespace
}  // namespace cb::build
