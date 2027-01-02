// Tests of formats/pe_x64_flow.hpp: an x64 program without an exception directory, its functions found from what its code calls.
#include "formats/pe_x64_flow.hpp"

#include <algorithm>
#include <functional>
#include <initializer_list>
#include <string_view>
#include <vector>

#include "core/testing.hpp"

using namespace cb;
namespace pe = cb::formats::pe;

namespace {

constexpr std::uint64_t kBase = 0x1000000;

void put(Bytes& b, std::size_t at, std::uint64_t v, int width) {
    for (int k = 0; k < width; ++k) b[at + static_cast<std::size_t>(k)] = static_cast<std::uint8_t>(v >> (8 * k));
}
void code(Bytes& b, std::uint32_t rva, std::initializer_list<int> bytes) {
    std::size_t at = rva - 0x1000 + 0x400;
    for (const int v : bytes) b[at++] = static_cast<std::uint8_t>(v);
}

// .text at 0x1000 (0x200 bytes, int3 where nothing is), .rdata at 0x2000 (0x200 bytes); the entry is 0x1000. `pdata`: with an exception directory of one entry.
Bytes image(bool pdata) {
    Bytes f(0x800, 0);
    f[0] = 'M', f[1] = 'Z';
    put(f, 0x3C, 0x80, 4);
    f[0x80] = 'P', f[0x81] = 'E';
    put(f, 0x84, 0x8664, 2), put(f, 0x86, 2, 2), put(f, 0x94, 0xF0, 2), put(f, 0x96, 0x22, 2);
    const std::size_t opt = 0x98;
    put(f, opt, 0x20B, 2), put(f, opt + 16, 0x1000, 4), put(f, opt + 20, 0x1000, 4), put(f, opt + 24, kBase, 8);
    put(f, opt + 32, 0x1000, 4), put(f, opt + 36, 0x200, 4), put(f, opt + 56, 0x3000, 4), put(f, opt + 60, 0x400, 4);
    put(f, opt + 68, 1, 2), put(f, opt + 108, 16, 4);
    if (pdata) put(f, opt + 112 + 3 * 8, 0x2100, 4), put(f, opt + 112 + 3 * 8 + 4, 12, 4);
    const std::size_t sec = opt + 0xF0;
    const auto section = [&](std::size_t at, std::string_view name, std::uint32_t rva, std::uint32_t raw, std::uint32_t flags) {
        std::copy(name.begin(), name.end(), f.begin() + static_cast<std::ptrdiff_t>(at));
        put(f, at + 8, 0x200, 4), put(f, at + 12, rva, 4), put(f, at + 16, 0x200, 4), put(f, at + 20, raw, 4), put(f, at + 36, flags, 4);
    };
    section(sec, ".text", 0x1000, 0x400, 0x60000020);
    section(sec + 40, ".rdata", 0x2000, 0x600, 0x40000040);
    std::fill(f.begin() + 0x400, f.begin() + 0x600, std::uint8_t{0xCC});
    code(f, 0x1000, {0xE8, 0x1B, 0, 0, 0,                     // call 1020
                     0x48, 0x8D, 0x05, 0x34, 0, 0, 0,         // lea rax, [1040]
                     0x74, 0x01, 0xC3,                        // je over the ret
                     0xE9, 0x4C, 0, 0, 0});                   // jmp 1060: a tail call
    code(f, 0x1020, {0x31, 0xC0, 0xC3});                      // called
    code(f, 0x1040, {0xFF, 0xE1, 0xE8, 0x39, 0, 0, 0, 0xC3}); // its address taken; jmp rcx, then a case that calls 1080
    code(f, 0x1060, {0xEB, 0x01, 0xC3, 0xC3});                // jumped to; its own jump stays inside it
    code(f, 0x1080, {0xC3});                                  // called from the case
    code(f, 0x10A0, {0xC3});                                  // its address in the data
    code(f, 0x10C0, {0xC3});                                  // nothing names it: aligned, after an end
    put(f, 0x608, kBase + 0x10A0, 8);
    put(f, 0x610, kBase + 0x10A1, 8);                         // (padding: no function)
    put(f, 0x618, kBase + 0x1002, 8);                         // (the middle of one)
    if (pdata) put(f, 0x700, 0x1020, 4), put(f, 0x704, 0x1023, 4), put(f, 0x708, 0x2180, 4), put(f, 0x780, 1, 1);
    return f;
}

}  // namespace

CB_TEST("formats.pe_x64_flow.functions_without_an_exception_directory", [] {
    const std::vector<std::uint32_t> want = {0x1000, 0x1020, 0x1040, 0x1060, 0x1080, 0x10A0, 0x10C0};
    CB_CHECK(pe::Image::parse(image(false)).x64_function_starts() == want);
});

// A compiler that pads with no-ops, and a switch whose cases are aligned as functions are: the cases are the function's own, the functions nothing calls are found.
CB_TEST("formats.pe_x64_flow.no_ops_are_padding_and_a_switchs_cases_are_no_functions", [] {
    Bytes f = image(false);
    std::fill(f.begin() + 0x400, f.begin() + 0x600, std::uint8_t{0x90});
    code(f, 0x1000, {0xFF, 0x24, 0xC5, 0x00, 0x20, 0x00, 0x01});   // jmp qword ptr [rax*8 + 0x1002000]
    code(f, 0x1010, {0x31, 0xC0, 0xC3});                           // a case
    code(f, 0x1020, {0x48, 0x8D, 0x0D, 0xF9, 0x10, 0, 0,           // ... another: lea rcx, [2120]; movsxd rax, [rcx + rax*4]; add rax, rcx; jmp rax
                     0x48, 0x63, 0x04, 0x81, 0x48, 0x01, 0xC8, 0xFF, 0xE0});
    code(f, 0x1040, {0xC3});                                       // a case of that one
    code(f, 0x1050, {0x31, 0xC0, 0xC3});                           // a function nothing names
    code(f, 0x1060, {0x31, 0xC0, 0xEB, 0xBE});                     // a piece of what is before: it jumps back into the middle of it
    code(f, 0x1070, {0x53, 0x5B, 0xC3});                           // another function
    std::fill(f.begin() + 0x473, f.begin() + 0x600, std::uint8_t{0xCC});
    std::fill(f.begin() + 0x600, f.end(), std::uint8_t{0});
    put(f, 0x600, kBase + 0x1010, 8), put(f, 0x608, kBase + 0x1020, 8);
    put(f, 0x720, 0x1040 - 0x2120 + (std::uint64_t{1} << 32), 4);
    const std::vector<std::uint32_t> want = {0x1000, 0x1050, 0x1070};
    CB_CHECK(pe::Image::parse(f).x64_function_starts() == want);
    // how long each table is: two addresses and then none; one distance, and then one that leads into another function
    put(f, 0x724, 0x1051 - 0x2120 + (std::uint64_t{1} << 32), 4);
    const std::map<std::uint32_t, std::vector<std::uint32_t>> tables = {{0x1000, {0x1010, 0x1020}}, {0x102E, {0x1040}}};
    CB_CHECK(formats::pe_x64_flow::tables(pe::Image::parse(f), {0x1000, 0x1050, 0x1070}) == tables);
});

// The last byte of a jump on a condition is CC, as padding is: what is behind it is the same function's, though a jump leads there.
CB_TEST("formats.pe_x64_flow.a_distance_of_cc_is_no_padding", [] {
    Bytes f = image(false);
    std::fill(f.begin() + 0x400, f.begin() + 0x600, std::uint8_t{0xCC});
    code(f, 0x1000, {0x85, 0xC9, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90});   // test ecx, ecx
    for (std::uint32_t at = 0x1008; at < 0x103C; ++at) code(f, at, {0x90});
    code(f, 0x1018, {0xEB, 0x26});                                       // jmp 0x1040
    code(f, 0x103C, {0xFF, 0xC9, 0x72, 0xCC});                           // dec ecx ; jb 0x100C
    code(f, 0x1040, {0x31, 0xC0, 0xC3});
    const std::vector<std::uint32_t> want = {0x1000};
    CB_CHECK(pe::Image::parse(f).x64_function_starts() == want);
});

CB_TEST("formats.pe_x64_flow.an_exception_directory_is_believed", [] {
    const std::vector<std::uint32_t> want = {0x1000, 0x1020};
    CB_CHECK(pe::Image::parse(image(true)).x64_function_starts() == want);
});

// A program of 3,000 functions with no padding between them, each `unit`: every function's reading would go on to the end of the program (PicassoWeb, 16 MB:
// over half an hour). What one has read, the next does not read again.
void read_once(const std::function<Bytes(std::uint32_t at, std::uint32_t end)>& unit) {
    constexpr std::uint32_t kCount = 3000, kUnit = 5, kFirst = 0x2000 + 5 * kCount + 1;
    Bytes f = image(false);
    f.resize(0x600);
    std::fill(f.begin() + 0x400, f.end(), std::uint8_t{0xCC});   // (only the functions below)
    for (std::uint32_t k = 0; k < kCount; ++k) {   // call each
        const std::size_t at = f.size();
        f.resize(at + 5);
        f[at] = 0xE8;
        put(f, at + 1, kFirst + k * kUnit - (0x2000 + 5 * k + 5), 4);
    }
    f.push_back(0xC3);
    std::vector<std::uint32_t> want = {0x2000};
    for (std::uint32_t k = 0; k < kCount; ++k) {
        want.push_back(kFirst + k * kUnit);
        const Bytes made = unit(kFirst + k * kUnit, kFirst + kCount * kUnit);
        f.insert(f.end(), made.begin(), made.end());
    }
    f.insert(f.end(), 16, std::uint8_t{0xCC});
    const std::uint32_t size = static_cast<std::uint32_t>(f.size() - 0x600);
    constexpr std::size_t kOptional = 0x98, kSection = kOptional + 0xF0 + 40;   // (the second section is code here, and holds the entry)
    put(f, kOptional + 16, 0x2000, 4), put(f, kOptional + 56, 0x10000, 4);
    put(f, kSection + 8, size, 4), put(f, kSection + 16, size, 4), put(f, kSection + 36, 0x60000020, 4);
    CB_CHECK(pe::Image::parse(f).x64_function_starts() == want);
}

CB_TEST("formats.pe_x64_flow.what_follows_a_function_is_read_once", [] {
    read_once([](std::uint32_t, std::uint32_t) { return Bytes{0xC3, 0x74, 0x03, 0x90, 0xC3}; });   // ret; then code nobody calls: je over the next function
    read_once([](std::uint32_t at, std::uint32_t end) {                                           // jmp to the program's last instruction, where no function starts
        Bytes b(5, 0xE9);
        put(b, 1, end - 1 - (at + 5), 4);
        return b;
    });
});
