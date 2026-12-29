// __near32 (docs/design/compiler-tools.md): the 16-bit compiler's pointer to a 32-bit offset in DS, as Windows 95's USER keeps
// its window structures behind. Reads and writes are bursts of inline code; what no burst carries is an error, not wrong code.
#include <filesystem>
#include <string>

#include "build/x86cc/x86cc.hpp"
#include "core/fs.hpp"
#include "core/testing.hpp"
#include "core/testing_work.hpp"

namespace stdfs = std::filesystem;
namespace x86cc = cb::build::x86cc;

namespace {

x86cc::Run compiled(const std::string& id, const std::string& text, std::string* object = nullptr) {
    const stdfs::path folder = cb::testing::work_path("near32-test") / id;
    std::error_code ec;
    stdfs::remove_all(folder, ec);
    stdfs::create_directories(folder);
    cb::fs::write_text(folder / "t.c", text);
    x86cc::Run run = x86cc::compile(x86cc::Target::i86, {"-bt=windows", "-mm", "-zu", "-zl", "-zq", "-s", "-3", "-oz", "t.c"}, folder);
    if (object && run.exit_code == 0) *object = cb::fs::read_text(folder / "t.obj");
    stdfs::remove_all(folder, ec);
    return run;
}

std::string compiled32(const std::string& id, const std::string& text) {
    const stdfs::path folder = cb::testing::work_path("near32-test") / id;
    std::error_code ec;
    stdfs::remove_all(folder, ec);
    stdfs::create_directories(folder);
    cb::fs::write_text(folder / "t.c", text);
    const x86cc::Run run = x86cc::compile(x86cc::Target::i386, {"-bt=nt", "-zq", "-s", "-zl", "-ox", "t.c"}, folder);
    CB_CHECK_EQ(run.exit_code, 0);
    const std::string object = run.exit_code == 0 ? cb::fs::read_text(folder / "t.obj") : std::string();
    stdfs::remove_all(folder, ec);
    return object;
}

bool holds(const std::string& object, std::initializer_list<int> bytes) {
    std::string s;
    for (int b : bytes) s += static_cast<char>(b);
    return object.find(s) != std::string::npos;
}

const std::string kWindow =
    "struct wnd { struct wnd __near32 *next; unsigned hwnd; unsigned long style; };\n"
    "typedef struct wnd __near32 *PWND;\n";

}  // namespace

CB_TEST("build.near32.reads_and_writes_go_through_a_32_bit_address", [] {
    if (!x86cc::available()) return;
    std::string object;
    // mov ax,[bp+6] / add ax,4 / mov dx,[bp+8] / adc dx,0 / shl edx,16 / mov dx,ax / mov ax,[edx]
    CB_CHECK_EQ(compiled("read", kWindow + "unsigned __pascal __far f(PWND p) { return p->hwnd; }\n", &object).exit_code, 0);
    CB_CHECK(holds(object, {0x8B, 0x46, 0x06, 0x05, 0x04, 0x00, 0x8B, 0x56, 0x08, 0x83, 0xD2, 0x00, 0x66, 0xC1, 0xE2, 0x10, 0x8B, 0xD0, 0x67, 0x8B, 0x02}));
    // the address goes to DX:AX and the value to CX, whatever order the generator takes the arguments in
    CB_CHECK_EQ(compiled("write", kWindow + "void __pascal __far f(PWND p, unsigned v) { p->hwnd = v; }\n", &object).exit_code, 0);
    CB_CHECK(holds(object, {0x8B, 0x4E, 0x06}));   // mov cx,[bp+6]: v (pascal: pushed last)
    CB_CHECK(holds(object, {0x66, 0xC1, 0xE2, 0x10, 0x8B, 0xD0, 0x67, 0x89, 0x0A}));
    // four bytes, and the address of an update worked out once
    CB_CHECK_EQ(compiled("update", kWindow + "void __far f(PWND p) { p->style |= 0x80000000UL; }\n", &object).exit_code, 0);
    CB_CHECK(holds(object, {0x67, 0x8B, 0x02, 0x67, 0x8B, 0x52, 0x02}));
    CB_CHECK(holds(object, {0x67, 0x89, 0x1A, 0x67, 0x89, 0x4A, 0x02}));
});

CB_TEST("build.near32.a_typedef_keeps_its_pointers_high_half", [] {
    if (!x86cc::available()) return;
    // (the kind was read off the typedef, which has none, and the assignment cut the pointer to its offset's low half)
    std::string object;
    CB_CHECK_EQ(compiled("typedef", kWindow + "extern PWND head; PWND __far f(void) { PWND p = head; return p; }\n", &object).exit_code, 0);
    CB_CHECK(!holds(object, {0x31, 0xD2}));   // no xor dx,dx
});

CB_TEST("build.near32.what_no_burst_carries_is_an_error", [] {
    if (!x86cc::available()) return;
    for (const char* body : {"struct s { int a, b, c; }; void f(struct s __near32 *p, struct s *q) { *q = *p; }\n",
                             "struct s { int a, b, c; }; void f(struct s __near32 *p, struct s *q) { *p = *q; }\n",
                             "float f(float __near32 *p) { return *p; }\n", "struct s { unsigned b : 3; }; int f(struct s __near32 *p) { return p->b; }\n"}) {
        const x86cc::Run run = compiled("refused", body);
        CB_CHECK_EQ(run.exit_code, 1);
        CB_CHECK(run.err.find("E1081") != std::string::npos || run.out.find("E1081") != std::string::npos);
    }
});

CB_TEST("build.x86cc.a_parameter_declared_the_old_way_keeps_its_volatile", [] {
    if (!x86cc::available()) return;
    // (the qualifier was dropped, and with it the store to b, which g reads through &a: GDI's CreateRectRgn)
    const std::string body = "{ a = 1; b = 2; g(&a); }\n", g = "extern void __far g(int *);\n";
    std::string old_way, prototype, plain;
    CB_CHECK_EQ(compiled("old", g + "void __cdecl __far f(a, b) int volatile a; int volatile b; " + body, &old_way).exit_code, 0);
    CB_CHECK_EQ(compiled("proto", g + "void __cdecl __far f(int volatile a, int volatile b) " + body, &prototype).exit_code, 0);
    CB_CHECK_EQ(compiled("plain", g + "void __cdecl __far f(a, b) int a; int b; " + body, &plain).exit_code, 0);
    const std::initializer_list<int> store = {0xC7, 0x46, 0x08, 0x02, 0x00};   // mov word [bp+8],2
    CB_CHECK(holds(old_way, store));
    CB_CHECK(holds(prototype, store));
    CB_CHECK(!holds(plain, store));
});

// A __stdcall name ends in the bytes of its arguments: a hundred and more were spelled `@:0` (10 taken for one digit), as
// OpenWatcom's own xtoa has it, and no assembler or linker took the name
CB_TEST("build.x86cc.a_stdcall_name_counts_a_hundred_bytes_of_arguments", [] {
    if (!x86cc::available()) return;
    const stdfs::path folder = cb::testing::work_path("near32-test/stdcall");
    std::error_code ec;
    stdfs::create_directories(folder);
    cb::fs::write_text(folder / "t.c", "struct s { char b[104]; };\nint __stdcall f(struct s a) { return a.b[3]; }\nint __stdcall g(struct s a, int b) { return b; }\n");
    const x86cc::Run run = x86cc::compile(x86cc::Target::i386, {"-bt=nt", "-zq", "-zl", "t.c"}, folder);
    CB_CHECK_EQ(run.exit_code, 0);
    const std::string object = run.exit_code == 0 ? cb::fs::read_text(folder / "t.obj") : std::string();
    stdfs::remove_all(folder, ec);
    CB_CHECK(object.find("_f@104") != std::string::npos);
    CB_CHECK(object.find("_g@108") != std::string::npos);
});

// Members of records, enumerations and TYPE in an __asm, and pointers that count from a variable, as Visual C++ takes them.
CB_TEST("build.x86cc.the_assembler_knows_members_and_a_pointer_counts_from_its_base", [] {
    if (!x86cc::available()) return;
    const stdfs::path folder = cb::testing::work_path("near32-test/members");
    std::error_code ec;
    stdfs::create_directories(folder);
    cb::fs::write_text(folder / "t.c", "struct in { short a, b; }; struct pt { int x, y; struct in z; }; enum { TWELVE = 12 };\n"
                                       "void f(void) { __asm { mov eax, [ebx].y\n movsx eax, [ebx].z.b\n inc [edx].x\n add eax, TWELVE\n } }\n"
                                       "char *base; int __based(base) *g(int *p) { return p; }\n");
    CB_CHECK_EQ(x86cc::compile(x86cc::Target::i386, {"-bt=nt", "-zq", "-zl", "-eoc", "-j", "-od", "-ecc", "-zmsc", "t.c"}, folder).exit_code, 0);
    const std::string object = cb::fs::read_text(folder / "t.obj");
    stdfs::remove_all(folder, ec);
    CB_CHECK(holds(object, {0x8B, 0x43, 0x04, 0x0F, 0xBF, 0x43, 0x0A, 0xFF, 0x02}));
    CB_CHECK(holds(object, {0x2B, 0x05}));      // sub eax,[base]
});

// Every static variable of a function has a place of its own (they once shared the first), and /Gr has other names than /Gz.
CB_TEST("build.x86cc.statics_of_a_function_have_places_and_a_default_convention_has_names", [] {
    if (!x86cc::available()) return;
    const stdfs::path folder = cb::testing::work_path("near32-test/statics");
    std::error_code ec;
    stdfs::create_directories(folder);
    cb::fs::write_text(folder / "t.c", "int s(int n) { static int k; static char c; { static int in; in += n; c++; return k += in + c; } }\n"
                                       "int v(int n, ...) { return n; }\nint main(void) { return s(1) + v(2, 3); }\n");
    const auto object = [&](const char* convention) {
        CB_CHECK_EQ(x86cc::compile(x86cc::Target::i386, {"-bt=nt", "-zq", "-zl", "-eoc", "-j", "-od", convention, "-zmsc", "t.c"}, folder).exit_code, 0);
        return cb::fs::read_text(folder / "t.obj");
    };
    const std::string plain = object("-ecc"), standard = object("-ecd"), fast = object("-ecf");
    stdfs::remove_all(folder, ec);
    // The size of .bss, the raw size in its section's header: three variables, each at a multiple of 4.
    const std::size_t bss = plain.find(std::string(".bss\0\0\0\0", 8));
    CB_CHECK(bss != std::string::npos);
    if (bss != std::string::npos) CB_CHECK_EQ(static_cast<int>(plain[bss + 16]), 12);
    CB_CHECK(standard.find("_s@4") != std::string::npos);
    CB_CHECK(fast.find("@s@4") != std::string::npos);
    CB_CHECK(fast.find("@v@") == std::string::npos);       // (one with ... stays cdecl)
    CB_CHECK(fast.find("@main@") == std::string::npos);
});

// The same for 16-bit code: the uninitialized segment has the length of both variables (records of type 98h: attributes, length).
CB_TEST("build.x86cc.statics_of_a_16_bit_function_have_places", [] {
    if (!x86cc::available()) return;
    const stdfs::path folder = cb::testing::work_path("near32-test/statics16");
    std::error_code ec;
    stdfs::create_directories(folder);
    cb::fs::write_text(folder / "t.c", "int s(int n) { static int k; { static int in; in += n; return k += in; } }\n");
    CB_CHECK_EQ(x86cc::compile(x86cc::Target::i86, {"-bt=windows", "-ms", "-zl", "-zq", "-s", "-ecc", "-oilr", "-zmsc", "t.c"}, folder).exit_code, 0);
    const std::string object = cb::fs::read_text(folder / "t.obj");
    stdfs::remove_all(folder, ec);
    const auto word = [&](std::size_t at) { return static_cast<unsigned char>(object[at]) + 256u * static_cast<unsigned char>(object[at + 1]); };
    bool found = false;
    for (std::size_t at = 0; at + 6 <= object.size(); at += 3 + word(at + 1))
        if (static_cast<unsigned char>(object[at]) == 0x98 && word(at + 4) == 4) found = true;
    CB_CHECK(found);
});

// CodeView 4 in the object: symbols and types of the function, its parameter, its variable and the program's.
CB_TEST("build.x86cc.debug_information_of_32_bit_code_is_codeview", [] {
    if (!x86cc::available()) return;
    const stdfs::path folder = cb::testing::work_path("near32-test/debug");
    std::error_code ec;
    stdfs::create_directories(folder);
    cb::fs::write_text(folder / "t.c", "struct pt { int x; };\nstruct pt where;\nint f(struct pt *p)\n{\n    int kept = p->x;\n    return kept;\n}\n");
    CB_CHECK_EQ(x86cc::compile(x86cc::Target::i386, {"-bt=nt", "-zq", "-zl", "-eoc", "-j", "-od", "-d1+", "-ecc", "-zmsc", "t.c"}, folder).exit_code, 0);
    const std::string object = cb::fs::read_text(folder / "t.obj");
    stdfs::remove_all(folder, ec);
    CB_CHECK(object.find(".debug$S") != std::string::npos);
    CB_CHECK(object.find(".debug$T") != std::string::npos);
    CB_CHECK(holds(object, {0x05, 0x02, 0, 0, 0, 0}));                                                          // the function
    CB_CHECK(holds(object, {0x00, 0x02, 0x08, 0, 0, 0, 0x02, 0x10, 0x01, 'p'}));                                // p: [ebp+8]
    CB_CHECK(holds(object, {0x00, 0x02, 0xFC, 0xFF, 0xFF, 0xFF, 0x74, 0x00, 0x04, 'k', 'e', 'p', 't'}));        // kept: [ebp-4], an int
    CB_CHECK(holds(object, {0, 0, 0, 0, 0, 0, 0x04, 0x00, 0x02, 'p', 't'}));                                     // the record: 4 bytes
});

// (OpenWatcom's own compiler had both wrong: a caller lost what it kept in EBX, ESI and EDI when an exception was caught, and an exception in a handler came
// back to that handler for ever)
CB_TEST("build.x86cc.a_caught_exception_keeps_the_callers_registers_and_leaves_its_try", [] {
    if (!x86cc::available()) return;
    const stdfs::path folder = cb::testing::work_path("near32-test") / "try";
    std::error_code ec;
    stdfs::remove_all(folder, ec);
    stdfs::create_directories(folder);
    cb::fs::write_text(folder / "t.c", "extern int g(int);\n"
                                       "int __stdcall f(int *p) { int r = 0; __try { __try { r = *p; } __except (1) { r = g(1); } } __except (1) { r = 2; } return r; }\n");
    CB_CHECK_EQ(x86cc::compile(x86cc::Target::i386, {"-bt=nt", "-zq", "-s", "-zl", "t.c"}, folder).exit_code, 0);
    const std::string object = cb::fs::read_text(folder / "t.obj");
    stdfs::remove_all(folder, ec);
    CB_CHECK(holds(object, {0x53, 0x56, 0x57, 0x55, 0x89, 0xE5}));   // push ebx / push esi / push edi / push ebp / mov ebp, esp
    // mov eax, 1 / call __Except / mov byte ptr [ebp - 10h], the number of the __try around the one that is over: 0, and none
    CB_CHECK(holds(object, {0xB8, 1, 0, 0, 0, 0xE8, 0, 0, 0, 0, 0xC6, 0x45, 0xF0, 0x00}));
    CB_CHECK(holds(object, {0xB8, 1, 0, 0, 0, 0xE8, 0, 0, 0, 0, 0xC6, 0x45, 0xF0, 0xFF}));
});

// (the generator of OpenWatcom worked out (unsigned)-1 % 11 with 64 bits: 4)
CB_TEST("build.x86cc.the_rest_of_an_unsigned_constant_is_that_of_32_bits", [] {
    if (!x86cc::available()) return;
    CB_CHECK(holds(compiled32("rest", "unsigned f(void) { int v = -1; return (unsigned)v % 11; }\n"), {0xB8, 3, 0, 0, 0}));   // mov eax,3
});

// (two conversions were made one, and the sign went all the way up)
CB_TEST("build.x86cc.a_signed_char_made_an_unsigned_short_and_then_an_int_has_no_sign_above", [] {
    if (!x86cc::available()) return;
    const std::string object = compiled32("widened", "long f(signed char *p) { unsigned short v = *p; return v + 128; }\n");
    CB_CHECK(holds(object, {0x66, 0x0F, 0xBE, 0x00, 0x0F, 0xB7, 0xC0}));   // movsx ax,byte ptr [eax] / movzx eax,ax
});

// (sar eax,4 / sar eax,1: right for signed numbers only)
CB_TEST("build.x86cc.an_unsigned_division_by_a_variable_that_is_a_power_of_two_is_no_arithmetic_shift", [] {
    if (!x86cc::available()) return;
    for (const char* by : {"16", "2"}) {
        const std::string number(by), object = compiled32("divided", "unsigned f(unsigned a) { unsigned b = " + number + "; return a / b; }\n");
        CB_CHECK(!holds(object, {0xC1, 0xF8}));
        CB_CHECK(!holds(object, {0xD1, 0xF8}));
        CB_CHECK(holds(object, {0x31, 0xD2, 0xF7}));   // xor edx,edx / div
        CB_CHECK(holds(compiled32("signed", "int f(int a) { int b = " + number + "; return a / b; }\n"), {0x99}));   // cdq, and the shift
    }
});

// ((int)4294967041u is -255: the rest was that of the longer number, 41)
CB_TEST("build.x86cc.the_rest_of_a_constant_made_signed_is_that_of_the_signed_number", [] {
    if (!x86cc::available()) return;
    CB_CHECK(holds(compiled32("signed-rest", "int f(void) { unsigned a = 4294967041U; int b = -100; return (int)a % b; }\n"), {0xB8, 0xC9, 0xFF, 0xFF, 0xFF}));   // mov eax,-55
});

// (cmp al,dl: the sign that b gets was left out)
CB_TEST("build.x86cc.a_comparison_for_equality_keeps_the_sign_that_is_made_wider", [] {
    if (!x86cc::available()) return;
    CB_CHECK(holds(compiled32("equal", "int f(unsigned char a, unsigned char b) { return a == (signed char)b; }\n"), {0x0F, 0xBE}));       // movsx
    CB_CHECK(!holds(compiled32("equal-same", "int f(signed char a, signed char b) { return a == b; }\n"), {0x0F, 0xBE}));   // still bytes
});

// (the compiler itself stopped with a divide error)
CB_TEST("build.x86cc.the_smallest_number_divided_by_minus_one_does_not_stop_the_compiler", [] {
    if (!x86cc::available()) return;
    CB_CHECK(holds(compiled32("smallest", "int f(void) { return (-2147483647 - 1) / -1; }\n"), {0xB8, 0, 0, 0, 0x80}));
    CB_CHECK(holds(compiled32("smallest-late", "int f(void) { int a = -2147483647 - 1, b = -1; return a / b; }\n"), {0xB8, 0, 0, 0, 0x80}));
});

// (the compiler stopped with internal error 30)
CB_TEST("build.x86cc.an_unread_comparison_of_a_volatile_local_is_compiled", [] {
    if (!x86cc::available()) return;
    const std::string object = compiled32("unread", "extern int g; void f(int p) { volatile int v = p; if (g) { p = (v < p); } }\n");
    CB_CHECK(!object.empty());
    CB_CHECK(!holds(object, {0x0F, 0x9C}));   // no setl
});
