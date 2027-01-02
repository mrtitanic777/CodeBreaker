// Tests of formats/pe_x64_arguments.hpp: what each function of an x64 image reads of what its caller gave it.
#include "formats/pe_x64_arguments.hpp"

#include <algorithm>
#include <initializer_list>

#include "core/testing.hpp"

using namespace cb;
namespace pe = cb::formats::pe;
using cb::formats::pe_x64_arguments::Arguments;

namespace {

using Stack = std::map<std::uint32_t, std::uint8_t>;

void put(Bytes& b, std::size_t at, std::uint64_t v, int width) {
    for (int k = 0; k < width; ++k) b[at + static_cast<std::size_t>(k)] = static_cast<std::uint8_t>(v >> (8 * k));
}

// An image with one code section at 0x1000: `functions`, each 0x40 bytes from the last.
std::map<std::uint32_t, Arguments> read(std::initializer_list<std::initializer_list<int>> functions) {
    Bytes f(0x400 + 0x1000, 0);
    f[0] = 'M', f[1] = 'Z';
    put(f, 0x3C, 0x80, 4);
    f[0x80] = 'P', f[0x81] = 'E';
    put(f, 0x84, 0x8664, 2), put(f, 0x86, 1, 2), put(f, 0x94, 0xF0, 2), put(f, 0x96, 0x22, 2);
    const std::size_t opt = 0x98, sec = opt + 0xF0;
    put(f, opt, 0x20B, 2), put(f, opt + 16, 0x1000, 4), put(f, opt + 24, 0x140000000, 8), put(f, opt + 32, 0x1000, 4), put(f, opt + 36, 0x200, 4);
    put(f, opt + 56, 0x3000, 4), put(f, opt + 60, 0x400, 4), put(f, opt + 108, 16, 4);
    f[sec] = '.', f[sec + 1] = 't';
    put(f, sec + 8, 0x1000, 4), put(f, sec + 12, 0x1000, 4), put(f, sec + 16, 0x1000, 4), put(f, sec + 20, 0x400, 4), put(f, sec + 36, 0x60000020, 4);
    std::fill(f.begin() + 0x400, f.end(), std::uint8_t{0xCC});
    std::set<std::uint32_t> starts;
    std::uint32_t at = 0x1000;
    for (const auto& code : functions) {
        std::size_t k = at - 0x1000 + 0x400;
        for (const int b : code) f[k++] = static_cast<std::uint8_t>(b);
        starts.insert(at);
        at += 0x40;
    }
    return formats::pe_x64_arguments::read(pe::Image::parse(f), starts);
}

}  // namespace

CB_TEST("formats.pe_x64_arguments.a_register_read_before_it_is_written_is_an_argument", [] {
    const auto got = read({
        {0x8B, 0x01, 0x03, 0xC2, 0xC3},                    // mov eax, [rcx] ; add eax, edx ; ret
        {0x33, 0xC9, 0x8B, 0xC1, 0xC3},                    // xor ecx, ecx ; mov eax, ecx ; ret
        {0xB9, 1, 0, 0, 0, 0x41, 0x0F, 0xB6, 0xC0, 0xC3},  // mov ecx, 1 ; movzx eax, r8b ; ret
        {0xF2, 0x0F, 0x58, 0xC1, 0xC3},                    // addsd xmm0, xmm1 ; ret
        {0x51, 0x59, 0xC3},                                // push rcx ; pop rcx ; ret    (room on the stack)
    });
    CB_CHECK((got.at(0x1000).integer == std::array<std::uint8_t, 6>{8, 4, 0, 0}));
    CB_CHECK(got.at(0x1040).none());
    CB_CHECK((got.at(0x1080).integer == std::array<std::uint8_t, 6>{0, 0, 1, 0}));
    CB_CHECK((got.at(0x10C0).floating == std::array<std::uint8_t, 8>{8, 8, 0, 0}));
    CB_CHECK(got.at(0x1100).none());
    CB_CHECK(!got.at(0x1000).calls && !got.at(0x1000).own_convention);
});

CB_TEST("formats.pe_x64_arguments.a_function_that_hands_a_register_on_takes_it_too", [] {
    const auto got = read({
        {0x48, 0x83, 0xEC, 0x28, 0xBA, 1, 0, 0, 0, 0xE8, 0x32, 0, 0, 0, 0x48, 0x83, 0xC4, 0x28, 0xC3},  // sub rsp, 28h ; mov edx, 1 ; call 1040 ; add rsp, 28h ; ret
        {0xE9, 0x3B, 0, 0, 0},                                                                          // jmp 1080
        {0x8B, 0x01, 0x03, 0xC2, 0x41, 0x03, 0xC0, 0xC3},                                               // mov eax, [rcx] ; add eax, edx ; add eax, r8d ; ret
        {0xE8, 0xBB, 0xFF, 0xFF, 0xFF, 0x8B, 0xC1, 0xC3},                                               // call 1080 ; mov eax, ecx ; ret    (RCX is the callee's by then)
    });
    CB_CHECK((got.at(0x1000).integer == std::array<std::uint8_t, 6>{8, 0, 4, 0}));   // (RDX is its own)
    CB_CHECK((got.at(0x1040).integer == std::array<std::uint8_t, 6>{8, 4, 4, 0}));
    CB_CHECK((got.at(0x10C0).integer == std::array<std::uint8_t, 6>{8, 4, 4, 0}));
    CB_CHECK(got.at(0x1000).calls && got.at(0x1040).calls && !got.at(0x1080).calls);
});

// What only a case of a switch reads is an argument too; what is as the caller left it where the code goes on through a pointer may be one.
CB_TEST("formats.pe_x64_arguments.the_cases_of_a_switch_are_read_and_a_pointer_is_not_followed", [] {
    const auto got = read({
        // lea rax, [1020] ; movsxd rcx, [rax + rcx*4] ; add rcx, rax ; jmp rcx ; 1010: mov eax, r8d ; ret ; 1014: mov eax, r9d ; ret ; the table at 1020
        {0x48, 0x8D, 0x05, 0x19, 0, 0, 0, 0x48, 0x63, 0x0C, 0x88, 0x48, 0x01, 0xC1, 0xFF, 0xE1, 0x44, 0x8B, 0xC0, 0xC3, 0x41, 0x8B, 0xC1, 0xC3,
         0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xF0, 0xFF, 0xFF, 0xFF, 0xF4, 0xFF, 0xFF, 0xFF, 0, 0, 0, 0x7F},
        {0x31, 0xD2, 0xFF, 0x61, 0x18},   // xor edx, edx ; jmp [rcx + 18h]
    });
    CB_CHECK((got.at(0x1000).integer == std::array<std::uint8_t, 6>{8, 0, 0, 4}) && got.at(0x1000).maybe_integer == 0);
    CB_CHECK((got.at(0x1040).integer == std::array<std::uint8_t, 6>{8, 0, 0, 0}) && got.at(0x1040).maybe_integer == 0xD);   // (RCX, R8, R9)
});

CB_TEST("formats.pe_x64_arguments.the_fifth_argument_is_on_the_stack", [] {
    const auto got = read({
        {0x48, 0x83, 0xEC, 0x18, 0x8B, 0x44, 0x24, 0x40, 0x48, 0x03, 0x44, 0x24, 0x48, 0x48, 0x83, 0xC4, 0x18, 0xC3},  // sub rsp, 18h ; mov eax, [rsp+40h] ; add rax, [rsp+48h] ; ...
        {0x89, 0x54, 0x24, 0x28, 0x8B, 0x44, 0x24, 0x28, 0xC3},                                                        // mov [rsp+28h], edx ; mov eax, [rsp+28h] ; ret
        {0x48, 0x8B, 0xC4, 0x48, 0x83, 0xEC, 0x28, 0x8B, 0x40, 0x30, 0x48, 0x83, 0xC4, 0x28, 0xC3},                    // mov rax, rsp ; sub rsp, 28h ; mov eax, [rax+30h] ; ...
    });
    CB_CHECK((got.at(0x1000).stack == Stack{{4, std::uint8_t{4}}, {5, std::uint8_t{8}}}));
    CB_CHECK(got.at(0x1040).stack.empty());
    CB_CHECK((got.at(0x1080).stack == Stack{{5, std::uint8_t{4}}}));
});

CB_TEST("formats.pe_x64_arguments.a_number_moved_to_an_integer_register_is_an_argument", [] {
    const auto got = read({
        {0x66, 0x48, 0x0F, 0x7E, 0xC1, 0x48, 0x8B, 0xC1, 0xC3},   // movq rcx, xmm0 ; mov rax, rcx ; ret
        {0x66, 0x0F, 0x7E, 0xC8, 0xC3},                           // movd eax, xmm1 ; ret
    });
    CB_CHECK_EQ(got.at(0x1000).floating[0], 8);
    CB_CHECK_EQ(got.at(0x1040).floating[1], 4);
});

CB_TEST("formats.pe_x64_arguments.how_much_of_the_result_is_set", [] {
    const auto got = read({
        {0x85, 0xC9, 0x0F, 0x9F, 0xC0, 0xC3},               // test ecx, ecx ; setg al ; ret
        {0x33, 0xC0, 0x85, 0xC9, 0x0F, 0x9F, 0xC0, 0xC3},   // xor eax, eax ; test ecx, ecx ; setg al ; ret
        {0x33, 0xC0, 0x85, 0xC9, 0x74, 0x02, 0xC3, 0x90, 0x66, 0x8B, 0xC1, 0xC3},
        {0x66, 0x8B, 0xC1, 0x85, 0xC9, 0x74, 0x03, 0x8B, 0xC1, 0xC3, 0xC3},   // mov ax, cx ; on one path mov eax, ecx
    });
    CB_CHECK_EQ(got.at(0x1000).result, 1);
    CB_CHECK_EQ(got.at(0x1040).result, 8);
    CB_CHECK_EQ(got.at(0x1080).result, 8);
    CB_CHECK_EQ(got.at(0x10C0).result, 2);
    CB_CHECK(!got.at(0x1000).zero_above && got.at(0x1080).zero_above);
    // (what stands above AL after a call is what that left there)
    const auto after = read({
        {0xE8, 0x3B, 0, 0, 0, 0xB0, 0x01, 0xC3},       // call 1040h ; mov al, 1 ; ret
        {0x48, 0x8B, 0xC1, 0xC3},                      // mov rax, rcx ; ret
        {0x48, 0x8B, 0xC1, 0xFF, 0xC8, 0xC3},          // mov rax, rcx ; dec eax ; ret
        {0x8B, 0xC1, 0x48, 0x98, 0xC3},                // mov eax, ecx ; cdqe ; ret
    });
    CB_CHECK_EQ(after.at(0x1000).result, 1);
    const auto elsewhere = read({
        {0x53, 0x48, 0x8B, 0xD9, 0xB3, 0x01, 0x8B, 0xC3, 0x5B, 0xC3},         // push rbx ; mov rbx, rcx ; mov bl, 1 ; mov eax, ebx ; pop rbx ; ret
        {0x53, 0x33, 0xDB, 0x85, 0xC9, 0x0F, 0x94, 0xC3, 0x8B, 0xC3, 0x5B, 0xC3},   // ... xor ebx, ebx ; test ecx, ecx ; sete bl ; ...
    });
    CB_CHECK_EQ(elsewhere.at(0x1000).result, 1);
    CB_CHECK_EQ(elsewhere.at(0x1040).result, 8);
    CB_CHECK(!after.at(0x1040).zero_above && after.at(0x1080).zero_above && !after.at(0x10C0).zero_above);
});

CB_TEST("formats.pe_x64_arguments.a_system_calls_stub_takes_what_every_call_gives_it", [] {
    const auto got = read({
        {0x4C, 0x8B, 0xD1, 0xB8, 5, 0, 0, 0, 0x0F, 0x05, 0xC3},                                                                       // mov r10, rcx ; mov eax, 5 ; syscall ; ret
        {0x48, 0x83, 0xEC, 0x38, 0xB9, 1, 0, 0, 0, 0xBA, 2, 0, 0, 0, 0x4D, 0x33, 0xC0, 0x4D, 0x33, 0xC9, 0xE8, 0xA7, 0xFF, 0xFF, 0xFF, 0x48, 0x83, 0xC4, 0x38, 0xC3},   // four set
        {0x48, 0x83, 0xEC, 0x38, 0xE8, 0xB7, 0xFF, 0xFF, 0xFF, 0xB9, 1, 0, 0, 0, 0xBA, 2, 0, 0, 0, 0xE8, 0x68, 0xFF, 0xFF, 0xFF, 0x48, 0x83, 0xC4, 0x38, 0xC3},          // after a call, two set
        {0x4C, 0x8B, 0xD1, 0xB8, 6, 0, 0, 0, 0x0F, 0x05, 0xC3},                                                                       // (nothing calls this one)
        {0x4C, 0x8B, 0xD1, 0xB8, 7, 0, 0, 0, 0x0F, 0x05, 0xC3},
        {0x48, 0x83, 0xEC, 0x38, 0xC7, 0x44, 0x24, 0x20, 9, 0, 0, 0, 0xE8, 0xAF, 0xFF, 0xFF, 0xFF, 0x48, 0x83, 0xC4, 0x38, 0xC3},     // mov dword ptr [rsp+20h], 9 ; call 1100
    });
    CB_CHECK(got.at(0x1000).handed);
    CB_CHECK((got.at(0x1000).integer == std::array<std::uint8_t, 6>{8, 8, 0, 0}));
    CB_CHECK(!got.at(0x10C0).handed);
    CB_CHECK((got.at(0x1100).integer == std::array<std::uint8_t, 6>{8, 8, 8, 8}));   // (nothing calls its caller: what that was given is not known)
    CB_CHECK((got.at(0x1100).stack == Stack{{4, std::uint8_t{8}}}));
});

CB_TEST("formats.pe_x64_arguments.the_fourth_arguments_address_is_va_start_where_a_fifth_is_given", [] {
    // mov [rsp+20h], r9 ; lea rax, [rsp+20h] ; ret    and a function that calls it with five, or with four
    // sub rsp, 28h ; mov [rsp+20h], eax (or [rsp+18h]) ; call 1000h ; add rsp, 28h ; ret
    const auto called = [](int at) {
        return read({{0x4C, 0x89, 0x4C, 0x24, 0x20, 0x48, 0x8D, 0x44, 0x24, 0x20, 0xC3}, {0x48, 0x83, 0xEC, 0x28, 0x89, 0x44, 0x24, at, 0xE8, 0xB3, 0xFF, 0xFF, 0xFF, 0x48, 0x83, 0xC4, 0x28, 0xC3}}).at(0x1000);
    };
    const Arguments five = called(0x20), four = called(0x18);
    CB_CHECK(five.variadic && five.named == 3 && five.integer[3] == 0);
    CB_CHECK(!four.variadic && four.integer[3] == 8);
});

CB_TEST("formats.pe_x64_arguments.what_va_arg_reads_is_not_counted", [] {
    // mov [rsp+10h], rdx ; mov [rsp+18h], r8 ; mov [rsp+20h], r9 ; lea rax, [rsp+10h] ; mov eax, [rcx] ; ret
    const auto got = read({{0x48, 0x89, 0x54, 0x24, 0x10, 0x4C, 0x89, 0x44, 0x24, 0x18, 0x4C, 0x89, 0x4C, 0x24, 0x20, 0x48, 0x8D, 0x44, 0x24, 0x10, 0x8B, 0x01, 0xC3},
                           {0x48, 0x2B, 0xE0, 0xC3}});   // sub rsp, rax ; ret    (__chkstk's kind)
    CB_CHECK(got.at(0x1000).variadic);
    CB_CHECK((got.at(0x1000).integer == std::array<std::uint8_t, 6>{8, 0, 0, 0}));
    CB_CHECK(got.at(0x1040).own_convention && !got.at(0x1000).own_convention);
});

// Code of a compiler for a Unix-like system: RDI and RSI hold the first two arguments, the seventh is right above the return address, and RDX the second word
// of a result.
CB_TEST("formats.pe_x64_arguments.system_v_functions_are_told_from_windows_ones", [] {
    using formats::pe_x64_arguments::Convention;
    const auto got = read({
        {0x8B, 0x07, 0x03, 0x06, 0xC3},                          // mov eax, [rdi] ; add eax, [rsi] ; ret
        {0x8B, 0xC7, 0x03, 0x44, 0x24, 0x08, 0xC3},              // mov eax, edi ; add eax, [rsp+8] ; ret
        {0x8B, 0x07, 0x48, 0x8B, 0x57, 0x08, 0xC3},              // mov eax, [rdi] ; mov rdx, [rdi+8] ; ret
        {0x57, 0x48, 0x8B, 0xF9, 0x8B, 0x07, 0x5F, 0xC3},        // push rdi ; mov rdi, rcx ; mov eax, [rdi] ; pop rdi ; ret    (Windows')
        {0x50, 0xE8, 0xBA, 0xFF, 0xFF, 0xFF, 0x48, 0x8B, 0xC2, 0x59, 0xC3},   // push rax ; call 0x10C0 ; mov rax, rdx ; pop rcx ; ret
        {0x50, 0xFF, 0x17, 0x48, 0x8B, 0xC2, 0x59, 0xC3},        // push rax ; call [rdi] ; mov rax, rdx ; pop rcx ; ret
    });
    CB_CHECK(got.at(0x1000).convention == Convention::SystemV && (got.at(0x1000).integer == std::array<std::uint8_t, 6>{8, 8, 0, 0, 0, 0}) && !got.at(0x1000).pair);
    CB_CHECK_EQ(got.at(0x1040).stack.size(), 1u);
    CB_CHECK_EQ(int{got.at(0x1040).stack.at(6)}, 4);
    CB_CHECK(got.at(0x1080).pair);
    CB_CHECK(got.at(0x10C0).convention == Convention::Windows && got.at(0x10C0).integer[0] == 8 && !got.at(0x10C0).pair);
    CB_CHECK(got.at(0x1140).pair_calls.contains(0x1141));
});

CB_TEST("formats.pe_x64_arguments.what_stands_after_a_call_that_never_returns_is_not_the_functions", [] {
    const auto got = read({
        {0x50, 0xE8, 0x3A, 0x00, 0x00, 0x00, 0xCC, 0x8B, 0x01, 0xC3},   // push rax ; call 0x1040 ; (padding, then another's code)
        {0xEB, 0xFE},                                                   // jmp $
        {0x50, 0xE8, 0xBA, 0xFF, 0xFF, 0xFF, 0xCC},                     // push rax ; call 0x1040
        {0x50, 0xE8, 0xBA, 0xFF, 0xFF, 0xFF, 0x8B, 0x01, 0xC3},         // push rax ; call 0x1080 ; mov eax, [rcx] ; ret
        {0xC3},
    });
    CB_CHECK(!got.at(0x1040).returns && !got.at(0x1000).returns && !got.at(0x1080).returns && !got.at(0x10C0).returns);
    CB_CHECK(got.at(0x10C0).integer[0] == 0);
    CB_CHECK(got.at(0x1100).returns);
});

CB_TEST("formats.pe_x64_arguments.a_function_of_windows_convention_hands_rsi_back", [] {
    const auto got = read({
        {0x50, 0x48, 0x89, 0xF9, 0xE8, 0x37, 0x00, 0x00, 0x00, 0x89, 0xF0, 0x59, 0xC3},                  // push rax ; mov rcx, rdi ; call 0x1040 ; mov eax, esi ; pop rcx ; ret
        {0x49, 0x89, 0xCA, 0xB8, 0x0F, 0x00, 0x00, 0x00, 0x0F, 0x05, 0xC3},                              // a system call's stub
        {0x8B, 0x07, 0x03, 0x06, 0xC3}, {0x8B, 0x07, 0x03, 0x06, 0xC3}, {0x8B, 0x07, 0x03, 0x06, 0xC3},   // mov eax, [rdi] ; add eax, [rsi] ; ret
    });
    CB_CHECK(got.at(0x1000).convention == formats::pe_x64_arguments::Convention::SystemV && got.at(0x1040).convention == formats::pe_x64_arguments::Convention::Windows);
    CB_CHECK(int{got.at(0x1000).integer[0]} == 8 && int{got.at(0x1000).integer[1]} == 4);
});

CB_TEST("formats.pe_x64_arguments.a_register_no_call_gives_anything_is_no_argument", [] {
    const auto got = read({
        {0x8B, 0x07, 0x03, 0x06, 0x44, 0x88, 0x07, 0xF2, 0x0F, 0x11, 0x27, 0xC3},                         // mov eax, [rdi] ; add eax, [rsi] ; mov [rdi], r8b ; movsd [rdi], xmm4 ; ret
        {0x50, 0xE8, 0x7A, 0x00, 0x00, 0x00, 0x48, 0x89, 0xDF, 0x48, 0x89, 0xDE, 0xE8, 0xAF, 0xFF, 0xFF, 0xFF, 0x59, 0xC3},   // push rax ; call 0x10C0 ; mov rdi, rbx ; mov rsi, rbx ; call 0x1000 ; ...
        {0x50, 0xE8, 0x3A, 0x00, 0x00, 0x00, 0x41, 0xB0, 0x01, 0x48, 0x89, 0xDF, 0x48, 0x89, 0xDE, 0xE8, 0x2C, 0x00, 0x00, 0x00, 0x59, 0xC3},   // ... mov r8b, 1 ; ... ; call 0x10C0
        {0x8B, 0x07, 0x03, 0x06, 0x44, 0x88, 0x07, 0xC3},                                                 // the same, without the last
        {0x8B, 0x07, 0x03, 0x06, 0xC3}, {0x8B, 0x07, 0x03, 0x06, 0xC3}, {0x8B, 0x07, 0x03, 0x06, 0xC3},   // mov eax, [rdi] ; add eax, [rsi] ; ret
    });
    CB_CHECK(got.at(0x1000).convention == formats::pe_x64_arguments::Convention::SystemV && int{got.at(0x1000).integer[1]} == 8);
    CB_CHECK(int{got.at(0x1000).integer[4]} == 0 && int{got.at(0x1000).floating[4]} == 0);
    CB_CHECK(int{got.at(0x10C0).integer[4]} == 1);
});

// RDX is the call's own on one way to the store (two words of it are read) and a copy of RAX on the other, after another call: that one gives one word.
CB_TEST("formats.pe_x64_arguments.a_register_set_after_the_call_is_none_of_its_result", [] {
    const auto got = read({
        {0x53, 0x85, 0xFF, 0x78, 0x0A, 0xE8, 0x36, 0x00, 0x00, 0x00, 0x48, 0x89, 0xC2, 0xEB, 0x05,                     // push rbx ; test edi, edi ; js L ; call 0x1040 ; mov rdx, rax ; jmp J
         0xE8, 0x6C, 0x00, 0x00, 0x00, 0x48, 0x89, 0x13, 0x48, 0x89, 0x43, 0x08, 0x5B, 0xC3},                         // L: call 0x1080 ; J: mov [rbx], rdx ; mov [rbx+8], rax ; pop rbx ; ret
        {0x8B, 0x17, 0x8B, 0x06, 0x03, 0xC2, 0xC3}, {0x8B, 0x17, 0x8B, 0x06, 0x03, 0xC2, 0xC3},                       // mov edx, [rdi] ; mov eax, [rsi] ; add eax, edx ; ret
        {0x8B, 0x07, 0x03, 0x06, 0xC3}, {0x8B, 0x07, 0x03, 0x06, 0xC3},
    });
    CB_CHECK(got.at(0x1040).convention == formats::pe_x64_arguments::Convention::SystemV);
    CB_CHECK(!got.at(0x1040).pair && got.at(0x1080).pair);
});

// A way out of it leaves RAX as it came: no result. Nor has one that goes on to it.
CB_TEST("formats.pe_x64_arguments.a_function_that_leaves_rax_as_it_was_gives_nothing_back", [] {
    const auto got = read({
        {0x50, 0x48, 0x85, 0xFF, 0x74, 0x07, 0x89, 0x37, 0xE8, 0x33, 0x00, 0x00, 0x00, 0x59, 0xC3},   // push rax ; test rdi, rdi ; je L ; mov [rdi], esi ; call 0x1040 ; L: pop rcx ; ret
        {0x48, 0x8B, 0x3F, 0x8B, 0x36, 0xE9, 0xB6, 0xFF, 0xFF, 0xFF},                                 // mov rdi, [rdi] ; mov esi, [rsi] ; jmp 0x1000
        {0x8B, 0x07, 0x03, 0x06, 0xC3},                                                              // mov eax, [rdi] ; add eax, [rsi] ; ret
        {0xF2, 0x0F, 0x10, 0x07, 0xF2, 0x0F, 0x58, 0x06, 0xC3},                                       // movsd xmm0, [rdi] ; addsd xmm0, [rsi] ; ret
        {0x0F, 0x10, 0x06, 0x0F, 0x11, 0x07, 0xC3},                                                  // movups xmm0, [rsi] ; movups [rdi], xmm0 ; ret
    });
    CB_CHECK(got.at(0x1000).no_result && got.at(0x1040).no_result && !got.at(0x1080).no_result);
    CB_CHECK(!got.at(0x10C0).no_result && got.at(0x1100).no_result);
});

// What a caller has in XMM0 after copying sixteen bytes is no argument of a function that only might read one (it calls through a pointer).
CB_TEST("formats.pe_x64_arguments.bytes_on_their_way_through_xmm0_are_no_argument", [] {
    const auto got = read({
        {0x50, 0x8B, 0x07, 0x03, 0x06, 0xFF, 0xD0, 0x59, 0xC3},                                      // push rax ; mov eax, [rdi] ; add eax, [rsi] ; call rax ; pop rcx ; ret
        {0x50, 0x0F, 0x10, 0x07, 0x0F, 0x11, 0x06, 0xE8, 0xB4, 0xFF, 0xFF, 0xFF, 0x59, 0xC3},        // push rax ; movups xmm0, [rdi] ; movups [rsi], xmm0 ; call 0x1000 ; pop rcx ; ret
        {0x50, 0xF2, 0x0F, 0x10, 0x07, 0xE8, 0xB6, 0xFF, 0xFF, 0xFF, 0x03, 0x06, 0x59, 0xC3},        // push rax ; movsd xmm0, [rdi] ; call 0x1040 ; add eax, [rsi] ; pop rcx ; ret
    });
    CB_CHECK_EQ(int(got.at(0x1000).maybe_floating & 1), 0);
    CB_CHECK_EQ(int(got.at(0x1040).maybe_floating & 1), 0);
});

// A Windows function's first argument is in RCX or in XMM0, never in both.
CB_TEST("formats.pe_x64_arguments.a_windows_argument_is_in_one_register_of_two", [] {
    const auto got = read({
        {0x48, 0x8B, 0x01, 0xF2, 0x0F, 0x58, 0xC1, 0xF2, 0x0F, 0x11, 0x01, 0xC3},                    // mov rax, [rcx] ; addsd xmm0, xmm1 ; movsd [rcx], xmm0 ; ret
    });
    CB_CHECK_EQ(int(got.at(0x1000).integer[0]), 8);
    CB_CHECK_EQ(int(got.at(0x1000).floating[0]), 0);
    CB_CHECK_EQ(int(got.at(0x1000).floating[1]), 8);
});

// Its callers read XMM0 after it: a number of the size they read, or, where they only copy the register, of the size it works with. One whose RAX is read has another result.
CB_TEST("formats.pe_x64_arguments.a_result_read_in_xmm0_is_a_floating_point_number", [] {
    const auto got = read({
        {0xF2, 0x0F, 0x10, 0x07, 0xC3},                                                              // movsd xmm0, [rdi] ; ret
        {0xF3, 0x0F, 0x10, 0x07, 0xC3},                                                              // movss xmm0, [rdi] ; ret
        {0xF2, 0x0F, 0x10, 0x07, 0x8B, 0x07, 0xC3},                                                  // movsd xmm0, [rdi] ; mov eax, [rdi] ; ret
        {0x53, 0x48, 0x89, 0xFB, 0xE8, 0x37, 0xFF, 0xFF, 0xFF, 0xF2, 0x0F, 0x11, 0x43, 0x08,         // push rbx ; mov rbx, rdi ; call 0x1000 ; movsd [rbx+8], xmm0
         0x48, 0x89, 0xDF, 0xE8, 0x6A, 0xFF, 0xFF, 0xFF, 0x0F, 0x28, 0xC8, 0xF3, 0x0F, 0x11, 0x0B,   // mov rdi, rbx ; call 0x1040 ; movaps xmm1, xmm0 ; movss [rbx], xmm1
         0x48, 0x89, 0xDF, 0xE8, 0x9B, 0xFF, 0xFF, 0xFF, 0x89, 0x03, 0x5B, 0xC3},                    // mov rdi, rbx ; call 0x1080 ; mov [rbx], eax ; pop rbx ; ret
    });
    CB_CHECK_EQ(int(got.at(0x1000).float_result), 8);
    CB_CHECK_EQ(int(got.at(0x1040).float_result), 4);
    CB_CHECK_EQ(int(got.at(0x1080).float_result), 0);
});

// What no call gives stays an argument in front of one that every call does: a Rust `assert_failed(kind, left, right, None, place)`, whose `None` leaves R8 as it is.
CB_TEST("formats.pe_x64_arguments.a_register_in_front_of_an_argument_stays_one", [] {
    const auto got = read({
        {0x8B, 0x06, 0x44, 0x88, 0x07, 0x44, 0x88, 0x4F, 0x09, 0xC3},   // mov eax, [rsi] ; mov [rdi], r8b ; mov [rdi+9], r9b ; ret
        {0x50, 0xE8, 0x7A, 0x00, 0x00, 0x00, 0x41, 0xB1, 0x01, 0x48, 0x89, 0xDF, 0x48, 0x89, 0xDE, 0xE8, 0xAC, 0xFF, 0xFF, 0xFF, 0x59, 0xC3},   // push rax ; call 0x10C0 ; mov r9b, 1 ; mov rdi, rbx ; mov rsi, rbx ; call 0x1000 ; ..
        {0x8B, 0x07, 0x03, 0x06, 0xC3}, {0x8B, 0x07, 0x03, 0x06, 0xC3}, {0x8B, 0x07, 0x03, 0x06, 0xC3},   // mov eax, [rdi] ; add eax, [rsi] ; ret
    });
    CB_CHECK(got.at(0x1000).convention == formats::pe_x64_arguments::Convention::SystemV);
    CB_CHECK(int{got.at(0x1000).integer[4]} == 1 && int{got.at(0x1000).integer[5]} == 1);
});

// A copy of an enum moves registers it was never given, and one caller happens to have something in them: three that most calls leave out are no arguments.
CB_TEST("formats.pe_x64_arguments.registers_most_calls_leave_out_are_no_arguments", [] {
    const auto got = read({
        {0x8B, 0x06, 0x89, 0x17, 0x89, 0x4F, 0x04, 0x44, 0x88, 0x47, 0x08, 0x44, 0x88, 0x4F, 0x09, 0xC3},   // mov eax, [rsi] ; mov [rdi], edx ; mov [rdi+4], ecx ; mov [rdi+8], r8b ; mov [rdi+9], r9b ; ret
        {0x50, 0xE8, 0x7A, 0x01, 0x00, 0x00, 0x48, 0x89, 0xDF, 0x48, 0x89, 0xDE, 0xE8, 0xAF, 0xFF, 0xFF, 0xFF, 0x59, 0xC3},   // push rax ; call 0x11C0 ; mov rdi, rbx ; mov rsi, rbx ; call 0x1000
        {0x50, 0xE8, 0x3A, 0x01, 0x00, 0x00, 0x48, 0x89, 0xDF, 0x48, 0x89, 0xDE, 0xE8, 0x6F, 0xFF, 0xFF, 0xFF, 0x59, 0xC3},   // the same
        {0x50, 0xE8, 0xFA, 0x00, 0x00, 0x00, 0x31, 0xD2, 0x31, 0xC9, 0x45, 0x31, 0xC0, 0x45, 0x31, 0xC9, 0x48, 0x89, 0xDF, 0x48, 0x89, 0xDE, 0xE8, 0x25, 0xFF, 0xFF, 0xFF, 0x59, 0xC3},   // ... with all four zero
        {0x8B, 0x07, 0x03, 0x06, 0xC3}, {0x8B, 0x07, 0x03, 0x06, 0xC3}, {0x8B, 0x07, 0x03, 0x06, 0xC3}, {0x8B, 0x07, 0x03, 0x06, 0xC3},
    });
    const auto& a = got.at(0x1000);
    CB_CHECK(a.convention == formats::pe_x64_arguments::Convention::SystemV && int{a.integer[0]} != 0 && int{a.integer[1]} != 0);
    for (const std::size_t k : {2, 3, 4, 5}) CB_CHECK_EQ(int{a.integer[k]}, 0);
});

CB_TEST("formats.pe_x64_arguments.system_vs_va_start_takes_the_named_arguments_only", [] {
    const auto got = read({
        {0x84, 0xC0, 0x74, 0x21,                                                                          // test al, al ; je past the stores
         0x0F, 0x29, 0x04, 0x24, 0x0F, 0x29, 0x4C, 0x24, 0x10, 0x0F, 0x29, 0x54, 0x24, 0x20,              // movaps [rsp], xmm0 ; ... xmm1 ; ... xmm2
         0x0F, 0x29, 0x1F, 0x0F, 0x29, 0x27, 0x0F, 0x29, 0x2F, 0x0F, 0x29, 0x37, 0x0F, 0x29, 0x3F,        // ... xmm3 to xmm7 (to [rdi])
         0x90, 0x90, 0x90, 0x90,
         0x48, 0x89, 0x74, 0x24, 0x08, 0x48, 0xB8, 0x08, 0, 0, 0, 0x30, 0, 0, 0, 0xC3},                   // mov [rsp+8], rsi ; mov rax, 3000000008h ; ret
        {0x8B, 0x07, 0x03, 0x06, 0xC3}, {0x8B, 0x07, 0x03, 0x06, 0xC3}, {0x8B, 0x07, 0x03, 0x06, 0xC3},   // mov eax, [rdi] ; add eax, [rsi] ; ret
    });
    CB_CHECK(got.at(0x1000).variadic && got.at(0x1000).named == 1 && !got.at(0x1000).own_convention);
    CB_CHECK((got.at(0x1000).integer == std::array<std::uint8_t, 6>{8, 0, 0, 0, 0, 0}) && (got.at(0x1000).floating == std::array<std::uint8_t, 8>{}));
});

CB_TEST("formats.pe_x64_arguments.a_result_handed_on_is_read_where_the_callers_caller_reads_it", [] {
    const auto got = read({
        {0x50, 0xE8, 0x3A, 0x00, 0x00, 0x00, 0x85, 0xC0, 0x59, 0xC3},   // push rax ; call 0x1040 ; test eax, eax ; pop rcx ; ret
        {0xE9, 0x3B, 0x00, 0x00, 0x00},                                 // jmp 0x1080
        {0x8B, 0xC1, 0xC3},                                             // mov eax, ecx ; ret
        {0x50, 0xE8, 0x3A, 0x00, 0x00, 0x00, 0x33, 0xC0, 0x59, 0xC3},   // push rax ; call 0x1100 ; xor eax, eax ; pop rcx ; ret
        {0x8B, 0xC1, 0xC3},
    });
    CB_CHECK(got.at(0x1040).result_read && got.at(0x1080).result_read);
    CB_CHECK(!got.at(0x1000).result_read && !got.at(0x1100).result_read);
});
