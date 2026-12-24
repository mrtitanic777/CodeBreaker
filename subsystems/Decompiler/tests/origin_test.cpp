// decompile/origin_test.cpp -- was a 16-bit function written in assembly, or made by a C compiler? Hand-assembled functions (each one a
// thing C compilers of the period never emit, or the plain C frame), the summary and the report, and the verdicts on a real module.
//
// Notes:
//  - module16() is not cached: it is worked out every time.
//  - the verdict is a typed record (Language, vectors of evidence); the Result is ordered by address.
//  - a REP prefix is found among the instruction's leading prefix bytes.
//  - `main` is split: the report is `report()`, the command line is the command layer's.
#include "decompile/origin.hpp"

#include <algorithm>
#include <format>

#include "core/error.hpp"
#include "core/fs.hpp"
#include "core/testing.hpp"
#include "formats/ne.hpp"

using namespace cb;
using namespace cb::decompile::origin;
namespace dsc = cb::decompile::describe;
using OriginResult = cb::decompile::origin::Result;

namespace {

// One function at offset 0 of its own segment, judged.
Origin origin_judged(const Bytes& bytes, bool g3 = false) {
    const dsc::Code16 code(bytes);
    Origin o;
    o.name = "f";
    judge(o, code, 0, static_cast<std::int64_t>(bytes.size()), {0}, g3, {}, 0);
    return o;
}

bool origin_has(const Origin& o, std::string_view kind) {
    return std::any_of(o.evidence.begin(), o.evidence.end(), [&](const std::string& e) { return e.starts_with(kind); });
}

bool origin_has_text(const std::string& text, std::string_view part) { return text.find(part) != std::string::npos; }

}  // namespace

CB_TEST("decompile.origin.a_plain_c_function_is_c", [] {
    // push bp ; mov bp,sp ; mov ax,[bp+4] ; pop bp ; ret
    const Origin o = origin_judged({0x55, 0x8B, 0xEC, 0x8B, 0x46, 0x04, 0x5D, 0xC3});
    CB_CHECK(o.language == Language::C);
    CB_CHECK(o.evidence.empty());
    CB_CHECK_EQ(o.describe(), "<f c: nothing either way>");
});

CB_TEST("decompile.origin.nothing_but_a_return_is_assembly", [] {
    const Origin o = origin_judged({0xCB});   // retf
    CB_CHECK(o.language == Language::Assembly);
    CB_CHECK_EQ(o.evidence.size(), std::size_t{1});
    CB_CHECK_EQ(o.evidence[0], "does nothing but return (0000 retf)");
    CB_CHECK_EQ(o.describe(), "<f assembly: does nothing but return (0000 retf)>");
});

// INT 25h and 26h return with the flags left on the stack: assembly whatever surrounds them (WINFILE's 3:0B90), where another INT is an _asm block in C.
CB_TEST("decompile.origin.a_read_of_a_disks_sectors_is_assembly", [] {
    // enter 200h, 0 / push ds / push bp / int n / lahf / popf / pop bp / pop ds / leave / retf
    const auto read = [](std::uint8_t vector) { return origin_judged({0xC8, 0x00, 0x02, 0x00, 0x1E, 0x55, 0xCD, vector, 0x9F, 0x9D, 0x5D, 0x1F, 0xC9, 0xCB}); };
    for (const std::uint8_t vector : {std::uint8_t{0x25}, std::uint8_t{0x26}}) {
        const Origin o = read(vector);
        CB_CHECK(o.language == Language::Assembly);
        CB_CHECK(origin_has(o, "leaves a word on the stack: INT 0x2"));
    }
    CB_CHECK(!origin_has(read(0x21), "leaves a word on the stack"));
});

CB_TEST("decompile.origin.what_c_never_emits", [] {
    struct Case {
        Bytes code;
        const char* evidence;   // the start of the first piece of evidence
    };
    const std::vector<Case> cases = {
        {{0x55, 0x8B, 0xEC, 0xE2, 0xFE, 0x5D, 0xC3}, "LOOP ("},                       // loop $
        {{0x55, 0x8B, 0xEC, 0xF9, 0x5D, 0xC3}, "STC: a result in the carry flag ("},   // stc
        {{0x55, 0x8B, 0xEC, 0xCD, 0x21, 0x5D, 0xC3}, "INT 0x21 ("},                   // int 21h
        {{0x55, 0x8B, 0xEC, 0xFA, 0x5D, 0xC3}, "CLI ("},                               // cli
        {{0x55, 0x8B, 0xEC, 0xAC, 0x5D, 0xC3}, "LODSB without REP ("},                 // lodsb alone
        {{0x55, 0x8B, 0xEC, 0x05, 0x01, 0x00, 0x5D, 0xC3}, "argument in AX ("},        // add ax,1 : AX read before it is written
        {{0x55, 0x8B, 0xEC, 0x66, 0xB8, 0x01, 0x00, 0x00, 0x00, 0x5D, 0xC3}, "32-bit register ("},   // mov eax,1
    };
    for (const Case& c : cases) {
        const Origin o = origin_judged(c.code);
        CB_CHECK(o.language == Language::Assembly);
        CB_CHECK(!o.evidence.empty());
        if (!o.evidence.empty()) CB_CHECK(o.evidence[0].starts_with(c.evidence));
    }
    // a REP string move is what C makes of memcpy: SI, DI and CX set up and saved, the flags set before the string instruction reads them
    //   push bp ; mov bp,sp ; push si ; push di ; push ds ; pop es ; mov si,[bp+4] ; mov di,[bp+6] ; mov cx,4 ; shr cx,1 ; rep movsw ; pop di ; pop si ; pop bp ; ret
    const Origin rep = origin_judged({0x55, 0x8B, 0xEC, 0x56, 0x57, 0x1E, 0x07, 0x8B, 0x76, 0x04, 0x8B, 0x7E, 0x06, 0xB9, 0x04, 0x00, 0xD1, 0xE9, 0xF3, 0xA5, 0x5F, 0x5E, 0x5D, 0xC3});
    CB_CHECK_EQ(rep.describe(), "<f c: nothing either way>");
    // the same without the REP is the lone string instruction of hand-written code
    const Origin lone = origin_judged({0x55, 0x8B, 0xEC, 0x56, 0x57, 0x8B, 0x76, 0x04, 0x8B, 0x7E, 0x06, 0xB9, 0x04, 0x00, 0xD1, 0xE9, 0xAD, 0x5F, 0x5E, 0x5D, 0xC3});
    CB_CHECK_EQ(lone.language == Language::Assembly, true);
    CB_CHECK_EQ(lone.evidence.at(0), "LODSW without REP (0010)");
    // the 32-bit register is no evidence in a module their linker made (C 7/8 under /G3), where it only addresses memory
    const Origin g3 = origin_judged({0x55, 0x8B, 0xEC, 0x66, 0xB8, 0x01, 0x00, 0x00, 0x00, 0x5D, 0xC3}, true);
    CB_CHECK(!origin_has(g3, "32-bit register"));
    // nor where one addresses memory (USER's 9:2CAC, `mov eax, [bp+8] / mov ax, [eax+54h]`: C with 32-bit pointers), but for the stack's own
    const Bytes window = {0x55, 0x8B, 0xEC, 0x66, 0x8B, 0x46, 0x08, 0x67, 0x8B, 0x40, 0x54, 0x5D, 0xC3};
    CB_CHECK(!origin_has(origin_judged(window, true), "32-bit register"));
    CB_CHECK(origin_has(origin_judged(window), "32-bit register"));
    CB_CHECK(origin_has(origin_judged({0x55, 0x8B, 0xEC, 0x67, 0x8B, 0x44, 0x24, 0x04, 0x5D, 0xC3}, true), "32-bit register"));   // mov ax, [esp+4]
});

CB_TEST("decompile.origin.a_number_in_a_register_for_a_pointers_function_is_assembly", [] {
    // push bp / mov bp, sp / mov ax, 106h / call far [12A8h] / leave / ret 4: KRNL386's registry functions
    CB_CHECK(origin_has(origin_judged({0x55, 0x8B, 0xEC, 0xB8, 0x06, 0x01, 0xFF, 0x1E, 0xA8, 0x12, 0xC9, 0xC2, 0x04, 0x00}, true), "calls through a pointer with an argument in AX ("));
    // the number pushed is C's, and one the pointer is found by
    CB_CHECK(!origin_has(origin_judged({0x55, 0x8B, 0xEC, 0xB8, 0x06, 0x01, 0x50, 0xFF, 0x1E, 0xA8, 0x12, 0xC9, 0xC2, 0x04, 0x00}, true), "calls through a pointer with"));
    CB_CHECK(!origin_has(origin_judged({0x55, 0x8B, 0xEC, 0xBB, 0xA8, 0x12, 0xFF, 0x1F, 0xC9, 0xC2, 0x04, 0x00}, true), "calls through a pointer with"));
});

CB_TEST("decompile.origin.memory_by_a_32_bit_offset_in_another_segment_is_assembly", [] {
    // push bp / mov bp, sp / mov eax, [bp+4] / mov es, [13A6h] / cmp es:[eax], ecx ... KRNL386's 3:06CA; the same at DS is C with 32-bit pointers
    const Bytes other{0x55, 0x8B, 0xEC, 0x66, 0x8B, 0x46, 0x04, 0x8E, 0x06, 0xA6, 0x13, 0x67, 0x26, 0x8B, 0x00, 0x5D, 0xC3};
    Bytes own = other;
    own.erase(own.begin() + 12);
    CB_CHECK(origin_has(origin_judged(other, true), "reaches memory by a 32-bit offset in another segment ("));
    CB_CHECK(!origin_has(origin_judged(own, true), "reaches memory by"));
    // GDI's 8:0976: push bp / mov bp, sp / les di, [bp+0Eh] / rep movsb with 32-bit offsets / leave / retf 0Ch; with push ds / pop es, C with 32-bit pointers
    CB_CHECK(origin_has(origin_judged({0x55, 0x8B, 0xEC, 0xC4, 0x7E, 0x0E, 0xF3, 0x67, 0xA4, 0xC9, 0xCA, 0x0C, 0x00}, true), "reaches memory by a 32-bit offset in another segment ("));
    CB_CHECK(!origin_has(origin_judged({0x55, 0x8B, 0xEC, 0x1E, 0x07, 0x90, 0xF3, 0x67, 0xA4, 0xC9, 0xCA, 0x0C, 0x00}, true), "reaches memory by"));
    CB_CHECK(!origin_has(origin_judged({0x55, 0x8B, 0xEC, 0xC4, 0x7E, 0x0E, 0xF3, 0xA4, 0xC9, 0xCA, 0x0C, 0x00}, true), "reaches memory by"));
});

// What 16-bit C has no word for, each lost in the C of KRNL386's functions for its hand-written and 32-bit callers.
CB_TEST("decompile.origin.whole_registers_and_flags_handed_back_are_assembly", [] {
    // push bp / mov bp, sp / push esi / push [bp+6] / call 14h / pop esi / pop bp / retf 2 (1:7D17's), and with ESI used, C's own
    CB_CHECK(origin_has(origin_judged({0x55, 0x8B, 0xEC, 0x66, 0x56, 0xFF, 0x76, 0x06, 0xE8, 0x09, 0x00, 0x66, 0x5E, 0x5D, 0xCA, 0x02, 0x00}, true), "keeps the whole of ESI for its caller ("));
    CB_CHECK(!origin_has(origin_judged({0x55, 0x8B, 0xEC, 0x66, 0x56, 0x66, 0x8B, 0x76, 0x06, 0x66, 0x5E, 0x5D, 0xCA, 0x02, 0x00}, true), "keeps the whole of ESI"));
    // ror eax, 10h / mov ax, dx / ror eax, 10h / pop bp / retf 4 (1:743E); shl eax, 10h / mov ax, dx / leave / ret (1:354C); movzx eax, ax / pop bp / ret (1:7420)
    const std::string_view whole = "gives its result in the whole of EAX (";
    CB_CHECK(origin_has(origin_judged({0x55, 0x8B, 0xEC, 0x66, 0xC1, 0xC8, 0x10, 0x8B, 0xC2, 0x66, 0xC1, 0xC8, 0x10, 0x5D, 0xCA, 0x04, 0x00}, true), whole));
    CB_CHECK(origin_has(origin_judged({0x55, 0x8B, 0xEC, 0x66, 0xC1, 0xE0, 0x10, 0x8B, 0xC2, 0xC9, 0xC3}, true), whole));
    CB_CHECK(origin_has(origin_judged({0x55, 0x8B, 0xEC, 0x66, 0x0F, 0xB7, 0xC0, 0x5D, 0xC3}, true), whole));
    // (a long given back in DX:AX: mov eax, [bp+4] / shld edx, eax, 10h / pop bp / ret)
    CB_CHECK(!origin_has(origin_judged({0x55, 0x8B, 0xEC, 0x66, 0x8B, 0x46, 0x04, 0x66, 0x0F, 0xA4, 0xC2, 0x10, 0x5D, 0xC3}, true), whole));
    // mov ax, [bp+4] / cmp ax, [bp+6] / leave / ret (1:5112), and the same with a jump that reads it
    CB_CHECK(origin_has(origin_judged({0x55, 0x8B, 0xEC, 0x8B, 0x46, 0x04, 0x3B, 0x46, 0x06, 0xC9, 0xC3}), "leaves its result in the flags ("));
    CB_CHECK(!origin_has(origin_judged({0x55, 0x8B, 0xEC, 0x8B, 0x46, 0x04, 0x3B, 0x46, 0x06, 0x74, 0x01, 0x40, 0xC9, 0xC3}), "leaves its result in the flags"));
});

CB_TEST("decompile.origin.an_argument_in_the_whole_of_eax", [] {
    const std::string_view whole = "argument in the whole of EAX (";
    // enter 8, 0 / mov eax, [eax+8] / mov [bp-6], ax / leave / ret (1:528E's)
    CB_CHECK(origin_has(origin_judged({0xC8, 0x08, 0x00, 0x00, 0x67, 0x66, 0x8B, 0x40, 0x08, 0x89, 0x46, 0xFA, 0xC9, 0xC3}, true), whole));
    // mov ax, [bp+4] / shl eax, 10h: the compiler's own way to put a long together; and xor eax, eax
    CB_CHECK(!origin_has(origin_judged({0x55, 0x8B, 0xEC, 0x8B, 0x46, 0x04, 0x66, 0xC1, 0xE0, 0x10, 0x5D, 0xC3}, true), whole));
    CB_CHECK(!origin_has(origin_judged({0x55, 0x8B, 0xEC, 0x66, 0x33, 0xC0, 0x66, 0x89, 0x46, 0xFC, 0x5D, 0xC3}, true), whole));
});

// KRNL386's 3:18BA tests a function's result as one 32-bit number; its C gave it back in DX:AX and left EAX's high half as it was.
CB_TEST("decompile.origin.a_result_read_in_the_whole_of_eax", [] {
    const auto read = [](std::initializer_list<std::uint8_t> after) {
        Bytes code{0xE8, 0x00, 0x00};
        code.insert(code.end(), after);
        return eax_read_whole_after(dsc::Code16(code).decode(0, static_cast<std::int64_t>(code.size()), true), 0).value_or(-1);
    };
    CB_CHECK_EQ(read({0x66, 0x0B, 0xC0, 0x74, 0x02}), std::int64_t{3});               // or eax, eax / jz
    CB_CHECK_EQ(read({0x66, 0x89, 0x46, 0xFA, 0xC3}), std::int64_t{3});               // mov [bp-6], eax
    CB_CHECK_EQ(read({0x8B, 0xF1, 0x66, 0x50, 0xC3}), std::int64_t{5});               // mov si, cx / push eax
    CB_CHECK_EQ(read({0x0B, 0xC0, 0x66, 0x33, 0xC0, 0xC3}), std::int64_t{-1});        // or ax, ax / xor eax, eax
    CB_CHECK_EQ(read({0x66, 0x0F, 0xB7, 0xC0, 0x66, 0x50}), std::int64_t{-1});        // movzx eax, ax / push eax
    CB_CHECK_EQ(read({0x66, 0xC1, 0xC8, 0x10, 0x8B, 0xC2, 0x66, 0xC1, 0xC8, 0x10}), std::int64_t{-1});   // ror eax, 10h / mov ax, dx / ror eax, 10h
    CB_CHECK_EQ(read({0x89, 0x46, 0xFA, 0xC3}), std::int64_t{-1});                    // mov [bp-6], ax
});

// GDI's 11:233D calls 11:006C, which gives the place it made in DI; its C went on with the DI it had, and wrote past a segment's end as Windows started.
CB_TEST("decompile.origin.a_result_given_back_in_di", [] {
    const auto decoded = [](Bytes code) { return dsc::Code16(code).decode(0, static_cast<std::int64_t>(code.size()), true); };
    const auto reads = [&](Bytes after, const Bytes& callee) {
        Bytes code{0xE8, 0x00, 0x00};
        code.insert(code.end(), after.begin(), after.end());
        const auto left = register_given_back(decoded(code), 0, decoded(callee));
        return left ? left->first + " " + std::to_string(left->second) : std::string();
    };
    const Bytes gives{0x56, 0x8E, 0x06, 0xF2, 0x01, 0x26, 0x8B, 0x3E, 0x08, 0x00, 0x5E, 0xC3};   // push si / mov es, [1F2h] / mov di, es:[8] / pop si / ret
    const Bytes keeps{0x57, 0x33, 0xFF, 0x5F, 0xC3};                                             // push di / xor di, di / pop di / ret
    const Bytes swaps{0x87, 0xFB, 0x33, 0xC0, 0xAB, 0x8B, 0xFB, 0xC3};                           // xchg bx, di / xor ax, ax / stosw / mov di, bx / ret
    CB_CHECK_EQ(reads({0x85, 0xFF, 0xC3}, gives), std::string("di 3"));                          // test di, di
    CB_CHECK_EQ(reads({0x85, 0xFF, 0xC3}, keeps), std::string());
    CB_CHECK_EQ(reads({0x85, 0xFF, 0xC3}, swaps), std::string());
    CB_CHECK_EQ(reads({0x33, 0xFF, 0x85, 0xFF, 0xC3}, gives), std::string());                    // xor di, di first
    CB_CHECK_EQ(reads({0x26, 0x8B, 0x07, 0xC3}, gives), std::string("es 3"));                    // mov ax, es:[bx]
    CB_CHECK_EQ(reads({0xC4, 0x5E, 0x04, 0x26, 0x8B, 0x07, 0xC3}, gives), std::string());        // les bx, [bp+4] first
    // (what C compilers write after any call: sbb cx, cx, all the carry; a switch's xchg ax, bx)
    const Bytes both{0x33, 0xC9, 0x33, 0xDB, 0xC3};
    CB_CHECK_EQ(reads({0x1B, 0xC9, 0xC3}, both), std::string());
    CB_CHECK_EQ(reads({0x93, 0xC3}, both), std::string());
});

// GDI's 1:3C02 calls 36A2 and returns; its own caller reads the flags 36A2 put in BL.
CB_TEST("decompile.origin.a_register_handed_on_by_a_caller", [] {
    const auto decoded = [](Bytes code) { return dsc::Code16(code).decode(0, static_cast<std::int64_t>(code.size()), true); };
    const auto handed = [&](Bytes after, const Bytes& callee) {
        Bytes code{0xE8, 0x00, 0x00};
        code.insert(code.end(), after.begin(), after.end());
        return register_handed_on(decoded(code), 0, decoded(callee), "bx").value_or("");
    };
    const Bytes flags{0x33, 0xC0, 0xB3, 0x10, 0xC2, 0x08, 0x00};                                  // xor ax, ax / mov bl, 10h / ret 8
    CB_CHECK_EQ(handed({0xEB, 0x01, 0x90, 0x07, 0xC9, 0xC2, 0x08, 0x00}, flags), std::string("bx"));   // jmp / pop es / leave / ret 8
    CB_CHECK_EQ(handed({0xC3}, Bytes{0x53, 0xE8, 0x00, 0x00, 0xB3, 0x10, 0xC3}), std::string("bx"));     // (push bx / call: an argument)
    CB_CHECK_EQ(handed({0xC3}, Bytes{0x53, 0xB3, 0x10, 0x5B, 0xC3}), std::string());              // (push bx .. pop bx: kept)
    CB_CHECK_EQ(handed({0x5B, 0xC3}, flags), std::string());                                      // pop bx / ret
    CB_CHECK_EQ(handed({0x33, 0xDB, 0xC3}, flags), std::string());                                // xor bx, bx / ret
    CB_CHECK_EQ(handed({0xC3}, Bytes{0x33, 0xC0, 0xC3}), std::string());                          // (a callee that leaves BX alone)
    CB_CHECK_EQ(handed({0x75, 0x03, 0x33, 0xDB, 0xC3, 0xC3}, flags), std::string("bx"));          // jnz: one way out with it
});

// KRNL386's 3:143C puts its result in AX and calls 1:7FA4, which gives AX back as it came; its C returned whatever the call left.
CB_TEST("decompile.origin.a_result_a_callee_keeps", [] {
    // push bp / mov bp, sp / push ds / push dx / push ax / .. / pop ax / pop dx / pop ds / pop bp / retf 4, and one that gives a result there
    const dsc::Code16 keeps(Bytes{0x55, 0x8B, 0xEC, 0x1E, 0x52, 0x50, 0xC5, 0x5E, 0x06, 0x33, 0xC0, 0x58, 0x5A, 0x1F, 0x5D, 0xCA, 0x04, 0x00});
    const dsc::Code16 gives(Bytes{0x55, 0x8B, 0xEC, 0x1E, 0x52, 0x33, 0xC0, 0x5A, 0x1F, 0x5D, 0xCA, 0x04, 0x00});
    const auto kept = [](const Bytes& caller, const dsc::Code16& callee) {
        const std::vector<dsc::Insn> body = dsc::Code16(caller).decode(0, static_cast<std::int64_t>(caller.size()), true);
        const auto call = std::find_if(body.begin(), body.end(), [](const dsc::Insn& i) { return i.mn == "lcall"; });
        return ax_kept_by_callee(body, static_cast<std::size_t>(call - body.begin()), callee, 0);
    };
    // mov ax, es:[si+2] / xor cx, cx / mov es, cx / push ds / push 1364h / lcall / ret
    const Bytes result = {0x26, 0x8B, 0x44, 0x02, 0x33, 0xC9, 0x8E, 0xC1, 0x1E, 0x68, 0x64, 0x13, 0x9A, 0, 0, 0, 0, 0xC3};
    CB_CHECK_EQ(kept(result, keeps).value_or(-1), std::int64_t{0});
    CB_CHECK(!kept(result, gives));
    // mov ax, [2] / push ax / push 1364h / lcall / ret: AX was for the argument
    CB_CHECK(!kept({0xA1, 0x02, 0x00, 0x50, 0x68, 0x64, 0x13, 0x9A, 0, 0, 0, 0, 0xC3}, keeps));
});

CB_TEST("decompile.origin.a_register_swapped_with_memory_is_assembly", [] {
    // push bp ; mov bp,sp ; mov ax,[bp+6] ; xchg [bp+4],ax ; mov [bp+6],ax ; pop bp ; ret 4 (GDI CREATERECTRGN swaps its four so)
    CB_CHECK(origin_has(origin_judged({0x55, 0x8B, 0xEC, 0x8B, 0x46, 0x06, 0x87, 0x46, 0x04, 0x89, 0x46, 0x06, 0x5D, 0xC2, 0x04, 0x00}), "swaps a register with memory ("));
    // enter 2,0 ; mov bx,[bp+4] ; xchg [bp-2],bx ; mov word [bx],0 ; xchg [bp-2],bx ; leave ; ret 2: a register lent by the compiler
    CB_CHECK(!origin_has(origin_judged({0xC8, 0x02, 0x00, 0x00, 0x8B, 0x5E, 0x04, 0x87, 0x5E, 0xFE, 0xC7, 0x07, 0x00, 0x00, 0x87, 0x5E, 0xFE, 0xC9, 0xC2, 0x02, 0x00}), "swaps a register with memory"));
});

CB_TEST("decompile.origin.ax_kept_for_the_caller_is_assembly", [] {
    // push ax / xor ax, ax / mov es, ax / and byte es:[16h], 7Fh / pop ax / ret (GDI's 1:4BF8), and without the pop
    CB_CHECK(origin_has(origin_judged({0x50, 0x33, 0xC0, 0x8E, 0xC0, 0x26, 0x80, 0x26, 0x16, 0x00, 0x7F, 0x58, 0xC3}), "keeps AX for its caller (0000 push)"));
    CB_CHECK(!origin_has(origin_judged({0x55, 0x8B, 0xEC, 0x8B, 0x46, 0x04, 0x50, 0xE8, 0x00, 0x00, 0x58, 0x5D, 0xC3}), "keeps AX for its caller"));
});

CB_TEST("decompile.origin.a_register_kept_for_the_caller_is_no_argument", [] {
    // push cx ; push bx ; mov bx,sp ; mov bx,ss:[bx+8] ; pop bx ; pop cx ; xor ax,ax ; retf 2 (USER's VALIDATEWINDOW, cut short)
    const Origin kept = origin_judged({0x51, 0x53, 0x8B, 0xDC, 0x36, 0x8B, 0x5F, 0x08, 0x5B, 0x59, 0x33, 0xC0, 0xCA, 0x02, 0x00});
    CB_CHECK(kept.language == Language::Assembly);
    CB_CHECK(origin_has(kept, "keeps CX for its caller (0000 push)"));
    CB_CHECK(!origin_has(kept, "argument in CX"));
    // push cx ; pop cx ; or ax,1 ; retf 2: the caller's AX given back with a bit set, no argument
    const Origin nonzero = origin_judged({0x51, 0x59, 0x0D, 0x01, 0x00, 0xCA, 0x02, 0x00});
    CB_CHECK(origin_has(nonzero, "gives back its caller's AX with bits set (0002 or ax, 1)"));
    CB_CHECK(!origin_has(nonzero, "argument in AX"));
    // push bx ; call near ; pop cx ; ret: BX passed on, not popped back into itself
    const Origin passed = origin_judged({0x53, 0xE8, 0x10, 0x00, 0x59, 0xC3});
    CB_CHECK(origin_has(passed, "argument in BX (0000 push)"));
    // mov ax,[1D16h] / pop di / leave / retf, reached by a jump back from: push bx ; int 2Fh ; pop bx (SETUPX's 5:0000, in short)
    const Origin round = origin_judged({0xEB, 0x07, 0xA1, 0x16, 0x1D, 0x8B, 0x16, 0xC9, 0xCB, 0x53, 0xBB, 0x33, 0x00, 0xCD, 0x2F, 0x5B, 0xEB, 0xF6});
    CB_CHECK(!origin_has(round, "argument in BX"));
    // push bp ; mov bp,sp ; push bx ; int 2Fh ; pop bx ; pop bp ; retf: an _asm block in a C function
    const Bytes saved{0x55, 0x8B, 0xEC, 0x53, 0xCD, 0x2F, 0x5B, 0x5D, 0xCB};
    Origin block = origin_judged(saved);
    compiler_forms(block, dsc::Code16(saved), 0, static_cast<std::int64_t>(saved.size()));
    CB_CHECK_EQ(block.describe(), "<f c: an _asm block (INT 0x2f (0004); keeps BX for its caller (0003 push))>");
    // push bp ; mov bp,sp ; push di ; push si ; xchg di,si ; int 21h ; pop si ; pop di ; pop bp ; ret (22:36C0): neither is used
    const Origin swapped = origin_judged({0x55, 0x8B, 0xEC, 0x57, 0x56, 0x87, 0xFE, 0xCD, 0x21, 0x5E, 0x5F, 0x5D, 0xC3});
    CB_CHECK(!origin_has(swapped, "argument in SI"));
});

// What the compiler itself makes that looks written by hand, in a C frame: C, and only there.
CB_TEST("decompile.origin.a_compilers_own_loop_table_and_memset_are_c", [] {
    const auto formed = [](const Bytes& bytes) {
        Origin o = origin_judged(bytes, true);
        compiler_forms(o, dsc::Code16(bytes), 0, static_cast<std::int64_t>(bytes.size()));
        return o.language;
    };
    CB_CHECK(formed({0x55, 0x8B, 0xEC, 0xB9, 0x04, 0x00, 0x90, 0xE2, 0xFD, 0x5D, 0xC3}) == Language::C);                                  // mov cx, 4 / nop / loop (NETDI's 17:06CE)
    CB_CHECK(formed({0x55, 0x8B, 0xEC, 0x2E, 0xA1, 0x0B, 0x13, 0x5D, 0xC3}) == Language::C);                                              // mov ax, cs:[130Bh] (SYSDETMG's 2:1354)
    CB_CHECK(formed({0x55, 0x8B, 0xEC, 0x57, 0x1E, 0x07, 0x33, 0xC0, 0x33, 0xC9, 0x33, 0xFF, 0xF3, 0xAB, 0x73, 0x01, 0xAA, 0x5F, 0x5D, 0xC3}) == Language::C);   // rep stosw / jae / stosb
    CB_CHECK(formed({0x55, 0x8B, 0xEC, 0x56, 0xEB, 0x06, 0x26, 0x80, 0x3C, 0x00, 0x74, 0x05, 0x8B, 0x76, 0x04, 0xEB, 0xF5, 0x5E, 0x5D, 0xC3}) == Language::C);   // SI set after the loop's test
    CB_CHECK(formed({0x55, 0x8B, 0xEC, 0x56, 0xEB, 0x00, 0x26, 0x80, 0x3C, 0x00, 0x74, 0x05, 0x8B, 0x76, 0x04, 0xEB, 0xF5, 0x5E, 0x5D, 0xC3}) == Language::Assembly);   // read as it came
    CB_CHECK(formed({0xB9, 0x04, 0x00, 0x90, 0xE2, 0xFD, 0xC3}) == Language::Assembly);                                                    // the loop without a frame
    CB_CHECK(formed({0x55, 0x8B, 0xEC, 0xE2, 0xFE, 0xAC, 0x5D, 0xC3}) == Language::Assembly);                                              // and beside a lone lodsb
});

// inc bp ; push bp ; mov bp,sp ; push ds ; call near ; pop ds ; pop bp ; dec bp ; retf: a compiler's far prologue (NETDI's fprintf). Without the frame it is
// a promise C does not make.
CB_TEST("decompile.origin.ds_kept_in_a_compilers_frame_is_no_assembly", [] {
    const Origin framed = origin_judged({0x45, 0x55, 0x8B, 0xEC, 0x1E, 0xE8, 0x10, 0x00, 0x1F, 0x5D, 0x4D, 0xCB});
    CB_CHECK(framed.language == Language::C);
    const Origin bare = origin_judged({0x1E, 0xE8, 0x10, 0x00, 0x1F, 0xCB});
    CB_CHECK(origin_has(bare, "keeps DS for its caller round a call"));
});

// GDI's 2:045F: DS made its new block's round LocalInit, which works on DS's heap. The same call with its own DS, a `_loadds` prologue's, is C.
CB_TEST("decompile.origin.a_call_with_another_segment_in_ds_is_assembly", [] {
    // push ds ; mov ds,dx ; call far 0:0 ; pop ds ; ret
    CB_CHECK(origin_has(origin_judged({0x1E, 0x8E, 0xDA, 0x9A, 0x00, 0x00, 0x00, 0x00, 0x1F, 0xC3}), "calls with another segment in DS (0003)"));
    // push ds ; mov ds,dx ; pop ds ; call far 0:0 ; ret -- its own again by then
    CB_CHECK(!origin_has(origin_judged({0x1E, 0x8E, 0xDA, 0x1F, 0x9A, 0x00, 0x00, 0x00, 0x00, 0xC3}), "calls with another segment in DS"));
    // mov ax,ds ; nop ; push bp ; mov bp,sp ; push ds ; mov ds,ax ; call far 0:0 ; pop ds ; pop bp ; retf
    CB_CHECK(!origin_has(origin_judged({0x8C, 0xD8, 0x90, 0x55, 0x8B, 0xEC, 0x1E, 0x8E, 0xD8, 0x9A, 0x00, 0x00, 0x00, 0x00, 0x1F, 0x5D, 0xCB}),
                         "calls with another segment in DS"));
});

// KEYBOARD.DRV's GetBIOSKeyProc and the interrupt handler after it, which only a vector knows: the function's own place ends at its return.
CB_TEST("decompile.origin.what_follows_a_function_unreached_is_not_its_own", [] {
    const auto rest = [](const Bytes& bytes) { return origin_rest(dsc::Code16(bytes), 0, static_cast<std::int64_t>(bytes.size())); };
    CB_CHECK_EQ(rest({0xA1, 0x08, 0x01, 0xCB, 0x1E, 0x50, 0x06, 0xE4, 0x60, 0x07, 0x58, 0x1F, 0xCF}), std::int64_t{4});   // mov ax,[108h] ; retf ; push ds ; ..
    CB_CHECK_EQ(rest({0xA1, 0x08, 0x01, 0xCB, 0x90, 0x00, 0xCC}), std::int64_t{0});                                          // only what fills up
    // mov bx,[bp+4] ; cmp ax,1 ; ja 13h ; mov bx,ax ; shl bx,1 ; jmp cs:[bx+13h] ; ret ; ret ; (0013) the switch's table: its own
    CB_CHECK_EQ(rest({0x3D, 0x01, 0x00, 0x77, 0x09, 0x8B, 0xD8, 0xD1, 0xE3, 0x2E, 0xFF, 0xA7, 0x10, 0x00, 0xC3, 0xC3, 0x0E, 0x00, 0x0F, 0x00}), std::int64_t{0});
    // cmp ax,1 ; jbe 8 ; jmp 15h ; (0008) shl ax,1 ; mov bx,ax ; jmp cs:[bx+11h] ; (0011) the table ; (0015) ret ; nop ; push bp ; .. -- the switch's
    // bound is not on the way that ends in its jump, and what comes after is another function (SUWIN's 1:24BA and the window procedure at 2B48)
    CB_CHECK_EQ(rest({0x3D, 0x01, 0x00, 0x76, 0x03, 0xE9, 0x0D, 0x00, 0xD1, 0xE0, 0x8B, 0xD8, 0x2E, 0xFF, 0xA7, 0x11, 0x00, 0x15, 0x00, 0x15, 0x00, 0xC3, 0x90,
                      0x55, 0x8B, 0xEC, 0x5D, 0xC3}), std::int64_t{0x16});
});

CB_TEST("decompile.origin.es_read_as_it_came_is_an_argument", [] {
    // push di ; mov di,dx ; mov dx,es:[di] ; pop di ; ret -- KRNL386's 1:51F2
    CB_CHECK(origin_has(origin_judged({0x57, 0x8B, 0xFA, 0x26, 0x8B, 0x15, 0x5F, 0xC3}), "argument in ES (0003)"));
    // push bp ; mov bp,sp ; les bx,[bp+4] ; mov ax,es:[bx] ; pop bp ; ret -- its own pointer
    CB_CHECK(origin_judged({0x55, 0x8B, 0xEC, 0xC4, 0x5E, 0x04, 0x26, 0x8B, 0x07, 0x5D, 0xC3}).language == Language::C);
    // push bp ; mov bp,sp ; push es ; mov es,[bp+4] ; mov ax,es:[0] ; pop es ; pop bp ; ret -- kept for the caller
    CB_CHECK(!origin_has(origin_judged({0x55, 0x8B, 0xEC, 0x06, 0x8E, 0x46, 0x04, 0x26, 0xA1, 0x00, 0x00, 0x07, 0x5D, 0xC3}), "argument in ES"));
});

CB_TEST("decompile.origin.an_error_exit_pushed_for_the_parameter_checks_is_assembly", [] {
    // push bp ; mov bp,sp ; push 0Fh ; mov bx,[bp+6] ; pop cx ; pop bp ; retf 2 ; (000F) retf 2 -- USER's CloseWindow, its two calls left out
    CB_CHECK(origin_has(origin_judged({0x55, 0x8B, 0xEC, 0x68, 0x0F, 0x00, 0x8B, 0x5E, 0x06, 0x90, 0x59, 0x5D, 0xCA, 0x02, 0x00, 0xCA, 0x02, 0x00}), "pushes its error exit (0003 push 000f)"));
    // the same with another number: an argument
    CB_CHECK(!origin_has(origin_judged({0x55, 0x8B, 0xEC, 0x68, 0x10, 0x00, 0x8B, 0x5E, 0x06, 0x90, 0x59, 0x5D, 0xCA, 0x02, 0x00}), "pushes its error exit"));
});

CB_TEST("decompile.origin.an_array_set_up_is_c", [] {
    // enter 0Ah, 0 / push di / push ss / pop es / lea di, [bp-0Ah] / mov ax, 0 / mov cx, 4 / rep stosw / stosb / pop di / leave / ret
    const Origin array = origin_judged({0xC8, 0x0A, 0x00, 0x00, 0x57, 0x16, 0x07, 0x8D, 0x7E, 0xF6, 0xB8, 0x00, 0x00, 0xB9, 0x04, 0x00, 0xF3, 0xAB, 0xAA, 0x5F, 0xC9, 0xC3});
    CB_CHECK_EQ(array.describe(), "<f c: nothing either way>");
});

CB_TEST("decompile.origin.a_number_pushed_for_a_call_is_no_return_address", [] {
    // push bp ; mov bp,sp ; push 0Ah ; call far ; pop bp ; ret: 0Ah is an instruction's place by chance (NETDI's texts)
    const Origin text = origin_judged({0x55, 0x8B, 0xEC, 0x6A, 0x0A, 0x9A, 0x00, 0x00, 0x00, 0xE0, 0x5D, 0xC3});
    CB_CHECK(!origin_has(text, "pushes a return address"));
    // push 6 ; jmp out of it ; ret: pushed to come back to
    const Origin own = origin_judged({0x68, 0x06, 0x00, 0xE9, 0x40, 0x00, 0xC3});
    CB_CHECK(origin_has(own, "pushes a return address of its own (0000 push 0006)"));
});

CB_TEST("decompile.origin.a_switch_takes_no_register_and_its_table_is_no_code", [] {
    // push bp ; mov bp,sp ; mov ax,[bp+4] ; cmp ax,2 ; ja 13 ; add ax,ax ; xchg bx,ax ; jmp cs:[bx+15h] ; pop bp ; ret ; then the table of
    // three offsets, 048Bh each -- `mov ax, [si]` read as code (TERMINAL's sub_2_2827)
    const Origin sw = origin_judged({0x55, 0x8B, 0xEC, 0x8B, 0x46, 0x04, 0x3D, 0x02, 0x00, 0x77, 0x08, 0x03, 0xC0, 0x93, 0x2E, 0xFF, 0xA7, 0x15, 0x00,
                                     0x5D, 0xC3, 0x8B, 0x04, 0x8B, 0x04, 0x8B, 0x04});
    CB_CHECK(!origin_has(sw, "argument in"));
    CB_CHECK(sw.language != Language::Assembly);
    // push bp ; mov bp,sp ; pop bp ; ret ; "copy": a string kept after the code is not read as instructions (SYSDETMG's 2:0594, "ARPL")
    const Origin text = origin_judged({0x55, 0x8B, 0xEC, 0x5D, 0xC3, 0x63, 0x6F, 0x70, 0x79, 0x00, 0x90});
    CB_CHECK_EQ(text.describe(), "<f c: nothing either way>");
    // the same with its table in the middle and an odd last byte in it that would start an instruction reaching past its end: what follows is read from the
    // table's end (NETDI's 13:0776)
    const Origin middle = origin_judged({0x55, 0x8B, 0xEC, 0x8B, 0x46, 0x04, 0x3D, 0x02, 0x00, 0x77, 0x0A, 0x03, 0xC0, 0x93, 0x2E, 0xFF, 0xA7, 0x13, 0x00,
                                         0x19, 0x00, 0x19, 0x00, 0x19, 0xD2, 0x33, 0xC0, 0x5D, 0xC3});
    CB_CHECK(!origin_has(middle, "argument in"));
    CB_CHECK(middle.language != Language::Assembly);
});

CB_TEST("decompile.origin.a_call_passed_on_and_a_jump_stub_are_assembly", [] {
    const Origin pass = origin_judged({0xE8, 0x10, 0x00, 0xC3});   // call near ; ret
    CB_CHECK(pass.language == Language::Assembly);
    CB_CHECK(origin_has(pass, "a call passed on (0000 call"));
    const Origin stub = origin_judged({0xE9, 0x10, 0x00});   // jmp near
    CB_CHECK(stub.language == Language::Assembly);
    CB_CHECK(origin_has(stub, "a jump stub (0000 jmp"));
    const Origin pop = origin_judged({0x59, 0x58, 0x50, 0x51, 0xCB});   // pop cx ; pop ax ; push ax ; push cx ; retf: takes its own return address
    CB_CHECK(pop.language == Language::Assembly);
    CB_CHECK(origin_has(pop, "pops its own return address (0000 pop cx)"));
});

CB_TEST("decompile.origin.the_summary_counts_languages_and_the_first_reason_of_each", [] {
    OriginResult r;
    auto add = [&](std::int64_t va, const char* name, Language l, std::vector<std::string> ev) {
        Origin o;
        o.va = va;
        o.name = name;
        o.language = l;
        o.evidence = std::move(ev);
        r.functions.emplace(va, std::move(o));
    };
    add(1, "a", Language::C, {});
    add(2, "b", Language::Assembly, {"LOOP (0003)", "CLI (0004)"});
    add(3, "c", Language::Assembly, {"CLI (0001)"});
    add(4, "d", Language::Assembly, {"STC: a result in the carry flag (0002)"});
    add(5, "e", Language::Assembly, {"CLI (0009)"});
    add(6, "f", Language::Assembly, {"LOOP (0009)"});
    const Summary s = r.summary();
    CB_CHECK_EQ(s.c, std::size_t{1});
    CB_CHECK_EQ(s.assembly, std::size_t{5});
    // CLI twice, LOOP twice (b and f: the first piece of each), STC once; ties in the order first met (LOOP before CLI)
    CB_CHECK_EQ(s.reasons.size(), std::size_t{3});
    CB_CHECK_EQ(s.reasons[0].first, "LOOP");
    CB_CHECK_EQ(s.reasons[0].second, std::size_t{2});
    CB_CHECK_EQ(s.reasons[1].first, "CLI");
    CB_CHECK_EQ(s.reasons[1].second, std::size_t{2});
    CB_CHECK_EQ(s.reasons[2].first, "STC: a result in the carry flag");
    // the report: a line of totals, the reasons, and with `list` a line for each function
    const std::string text = report("m.dll", r, false);
    CB_CHECK(text.starts_with("m.dll: 6 functions -- 1 C, 5 assembly\n"));
    CB_CHECK(origin_has_text(text, "     2  LOOP\n"));
    CB_CHECK(!origin_has_text(text, "  a  "));
    const std::string listed = report("m.dll", r, true);
    CB_CHECK(origin_has_text(listed, "  b                            assembly  LOOP (0003); CLI (0004)\n"));
    CB_CHECK(origin_has_text(listed, "  a                            c         \n"));
    // a C function with a compiler's fingerprint lists it
    OriginResult c;
    Origin o;
    o.va = 9;
    o.name = "h";
    o.compiler = {"calls __aFldiv", "_fastcall (arguments in AX)"};
    c.functions.emplace(9, o);
    CB_CHECK(origin_has_text(report("x", c, true), "  h                            c         calls __aFldiv; _fastcall (arguments in AX)\n"));
    CB_CHECK_EQ(o.describe(), "<h c: calls __aFldiv; _fastcall (arguments in AX)>");
});

CB_TEST("decompile.origin.verdicts_on_a_real_module", [] {
    const std::filesystem::path path = testing::data_path("formats/testdata/lzexpand.dll");
    fs::ScopedTempDir dir("cb-origin");
    dsc::NoKnowledge knowledge;
    const formats::ne::Module module = formats::ne::Module::open_file(path);
    const OriginResult r = module16(module, dir.path(), knowledge);
    CB_CHECK(!r.functions.empty());
    const Summary s = r.summary();
    CB_CHECK_EQ(s.c + s.assembly, r.functions.size());
    std::size_t reasons = 0;
    for (const auto& [kind, n] : s.reasons) reasons += n;
    CB_CHECK_EQ(reasons, s.assembly);   // every assembly function says why (the first piece of its evidence)
    for (const auto& [va, o] : r.functions) {
        CB_CHECK_EQ(o.va, va);
        CB_CHECK(!o.name.empty());
        // assembly says why; C says nothing against itself
        CB_CHECK_EQ(o.language == Language::Assembly, !o.evidence.empty());
    }
    // reviewed by hand against the disassembly: the DOS-facing routines of segment 11 are assembly (INT 21h, JCXZ, jumps into shared tails,
    // their own code segment read), the rest of LZEXPAND is C
    CB_CHECK_EQ(r.functions.size(), std::size_t{46});
    CB_CHECK_EQ(s.c, std::size_t{34});
    CB_CHECK_EQ(s.assembly, std::size_t{12});
    CB_CHECK_EQ(s.reasons.front().first, "reads its code segment");
    CB_CHECK_EQ(s.reasons.front().second, std::size_t{4});
    auto verdict = [&](std::string_view name) -> const Origin& {
        for (const auto& [va, o] : r.functions) {
            if (o.name == name) return o;
        }
        throw InternalError("no such function");
    };
    CB_CHECK(verdict("LZINIT").language == Language::C);
    CB_CHECK(verdict("LZCOPY").language == Language::C);
    CB_CHECK(verdict("sub_11_00D8").language == Language::Assembly);
    CB_CHECK_EQ(verdict("sub_11_00D8").evidence.at(1), "INT 0x21 (00f9)");
    CB_CHECK_EQ(verdict("sub_11_02E2").evidence.at(0), "LODSW without REP (02f6)");
    CB_CHECK(verdict("sub_5_0052").language == Language::C);   // (00AC is `sub cx, [54h] / sbb si, si`, a borrow kept: no argument in SI)
    // asked again, the same
    const OriginResult again = module16(module, dir.path(), knowledge);
    CB_CHECK_EQ(report("lzexpand.dll", r, true), report("lzexpand.dll", again, true));
    // functions found besides the module's own tables are judged too
    std::map<std::int64_t, std::string> more;
    const std::int64_t first = r.functions.begin()->first;
    more[first] = "renamed";   // already there: not replaced
    CB_CHECK_EQ(module16(module, dir.path(), knowledge, &more).functions.at(first).name, r.functions.at(first).name);
    CB_CHECK(report("lzexpand.dll", r, false).starts_with(std::format("lzexpand.dll: {} functions -- {} C, {} assembly\n", r.functions.size(), s.c, s.assembly)));
});

// KEYBOARD's 9:0B73 calls 9:0BAA, which writes at ES:DI, with both as its own caller left them (ES put away and taken back round a read of the BIOS's
// data): it takes them too, and its caller ENABLE, which loads them, is assembly with it. ENABLE's C loaded nothing, and Windows stopped at a blue screen.
CB_TEST("decompile.origin.registers_handed_on_to_an_inner_routine_are_arguments", [] {
    const std::filesystem::path path = testing::data_path("decompile/testdata/describe/keyboard.drv");
    fs::ScopedTempDir dir("cb-origin");
    dsc::NoKnowledge knowledge;
    const OriginResult r = module16(formats::ne::Module::open_file(path), dir.path(), knowledge);
    const auto says = [&](std::int64_t off, std::string_view what) {
        const auto at = r.functions.find(dsc::address(9, off));
        if (at == r.functions.end()) return false;
        return at->second.language == Language::Assembly &&
               std::any_of(at->second.evidence.begin(), at->second.evidence.end(), [&](const std::string& e) { return origin_has_text(e, what); });
    };
    CB_CHECK(says(0x0B73, "argument in ES"));
    CB_CHECK(says(0x0B3C, "with arguments in registers"));
    // (TOASCIIEX calls 9:0871 and writes at ES:DI, which it loads again first with `les di, [bp+0Ch]`: nothing 9:0871 left is read)
    CB_CHECK(!says(0x0871, "its caller reads what it left in ES"));
});

// Calls to compiler helpers: near and far calls to the C compiler's own helpers (named)
// are noted in the function's compiler notes; a call to any other function is not.
CB_TEST("decompile.origin.a_call_to_a_compiler_helper_is_noted_near_or_far", [] {
    const std::int64_t base = dsc::address(1, 0);
    Bytes code = {0x55, 0x8B, 0xEC};                                                   // push bp ; mov bp,sp
    auto le16 = [&](std::int64_t v) {
        code.push_back(static_cast<std::uint8_t>(v & 0xFF));
        code.push_back(static_cast<std::uint8_t>((v >> 8) & 0xFF));
    };
    code.push_back(0xE8);                                                              // call near 0x20
    le16(0x20 - static_cast<std::int64_t>(code.size() + 2));
    for (const std::int64_t target : {0x30, 0x40}) {                                   // call far selector:0x30 / :0x40 (not a helper)
        code.push_back(0x9A);
        le16(target);
        le16(base >> 16);
    }
    code.push_back(0x5D);
    code.push_back(0xCB);                                                              // pop bp ; retf
    code.resize(0x20, 0);
    code.push_back(0xCB);
    code.resize(code.size() + 0x0F, 0);
    code.push_back(0xCB);
    code.resize(code.size() + 0x20, 0);
    const std::map<std::int64_t, std::string> names = {{base, "caller"}, {base + 0x20, "__aNlmul"}, {base + 0x30, "__aFuldiv"}, {base + 0x40, "other"}};
    const dsc::Code16 segment(code);
    Origin o;
    o.name = "caller";
    judge(o, segment, 0, 0x20, {0, 0x20, 0x30, 0x40}, false, names, base);
    CB_CHECK((o.compiler == std::vector<std::string>{"calls __aNlmul", "calls __aFuldiv"}));
});
