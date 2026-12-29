// Tests of the comparison of calls (build/calls_compared.hpp), on modules of one segment made up here: a function at 0, and two it calls at 40h and 50h.
#include "build/calls_compared.hpp"

#include <array>

#include "core/testing.hpp"

namespace {

using namespace cb;
using namespace cb::build::calls_compared;

struct CcFixup {
    std::uint8_t source, flags;
    std::uint16_t offset, module, ordinal;
};

// The segment: `code`, and a return at 40h and at 50h.
formats::ne::Module cc_module(std::initializer_list<int> code, const std::vector<CcFixup>& fixups = {}) {
    Bytes image(0x160, 0xCC);
    std::fill_n(image.begin(), 0x100, std::uint8_t{0});
    const auto put16 = [&](std::size_t at, std::size_t v) {
        image[at] = static_cast<std::uint8_t>(v);
        image[at + 1] = static_cast<std::uint8_t>(v >> 8);
    };
    const auto text = [&](std::size_t at, std::string_view s) { std::copy(s.begin(), s.end(), image.begin() + static_cast<std::ptrdiff_t>(at)); };
    constexpr std::size_t h = 0x40, segments = 0x40, names = 0x48, modules = 0x4D, imported = 0x4F, entries = 0x57;
    text(0, "MZ");
    put16(0x3C, h);
    text(h, "NE");
    image[h + 2] = 5;
    for (const auto& [at, v] : std::initializer_list<std::pair<std::size_t, std::size_t>>{{0x04, entries}, {0x06, 1}, {0x0C, 0x8000}, {0x1C, 1}, {0x1E, 1}, {0x22, segments}, {0x24, names},
                                                                                          {0x26, names}, {0x28, modules}, {0x2A, imported}, {0x32, 4}, {segments, 0x10}, {segments + 2, 0x60},
                                                                                          {segments + 4, 0x0100}, {segments + 6, 0x60}, {modules, 1}})
        put16(h + at, v);
    image[h + 0x36] = 2;
    text(h + names, std::string_view("\x01T\x00\x00\x00", 5));
    text(h + imported, std::string_view("\x00\x06KERNEL", 8));
    std::size_t at = 0x100;
    for (const int byte : code) image[at++] = static_cast<std::uint8_t>(byte);
    image[0x140] = image[0x150] = 0xC3;
    image.push_back(static_cast<std::uint8_t>(fixups.size()));
    image.push_back(0);
    for (const CcFixup& f : fixups) {
        image.insert(image.end(), {f.source, f.flags});
        for (const std::uint16_t v : {f.offset, f.module, f.ordinal}) image.insert(image.end(), {static_cast<std::uint8_t>(v), static_cast<std::uint8_t>(v >> 8)});
    }
    return formats::ne::Module::open(std::move(image));
}

// What is found, one after the other.
std::string cc_found(const formats::ne::Module& original, const formats::ne::Module& ours) {
    const std::array<Function, 3> functions = {{{"f", {1, 0}, {1, 0}, true}, {"g", {1, 0x40}, {1, 0x40}}, {"h", {1, 0x50}, {1, 0x50}}}};
    const Compared c = compare(original, ours, functions);
    std::string out;
    for (const Finding& f : c.findings) out += text_of(f) + "\n";
    for (const std::string& name : c.not_followed) out += name + " not followed\n";
    return out;
}

}  // namespace

CB_TEST("build.calls_compared.a_loop_may_be_written_another_way", [] {
    // for (i = 0; i < 5; i++) g();  with the test before the first time, and without it
    const auto original = cc_module({0x33, 0xF6, 0x83, 0xFE, 0x05, 0x7D, 0x06, 0xE8, 0x36, 0x00, 0x46, 0xEB, 0xF5, 0xC3});
    const auto ours = cc_module({0x33, 0xF6, 0xE8, 0x3B, 0x00, 0x46, 0x83, 0xFE, 0x05, 0x7C, 0xF7, 0xC3});
    CB_CHECK_EQ(cc_found(original, ours), "");
});

CB_TEST("build.calls_compared.what_the_function_knows_is_not_asked_for_again", [] {
    // if (!(e = g())) { h(); if (!e) g(); }
    const auto original = cc_module({0xE8, 0x3D, 0x00, 0x8B, 0xF0, 0x0B, 0xF0, 0x75, 0x0A, 0xE8, 0x44, 0x00, 0x0B, 0xF6, 0x75, 0x03, 0xE8, 0x2D, 0x00, 0xC3});
    const auto ours = cc_module({0xE8, 0x3D, 0x00, 0x8B, 0xF0, 0x0B, 0xF0, 0x75, 0x06, 0xE8, 0x44, 0x00, 0xE8, 0x31, 0x00, 0xC3});
    CB_CHECK_EQ(cc_found(original, ours), "");
});

CB_TEST("build.calls_compared.a_call_that_is_not_there", [] {
    const auto ours = cc_module({0xC3});
    CB_CHECK_EQ(cc_found(cc_module({0xE8, 0x3D, 0x00, 0xC3}), ours), "f: never calls g\n");
    CB_CHECK_EQ(cc_found(cc_module({0x9A, 0xFF, 0xFF, 0x00, 0x00, 0xC3}, {{3, 1, 1, 1, 5}}), ours), "f: never calls KERNEL.5\n");
    // as its last thing, by a condition: or ax,ax / jz g / ret
    const auto by_jump = cc_module({0x0B, 0xC0, 0x74, 0x3C, 0xC3});
    CB_CHECK_EQ(cc_found(by_jump, ours), "f: never calls g\n");
    CB_CHECK_EQ(cc_found(by_jump, by_jump), "");
    // the look at the stack at the start of a function: mov ax,2 / call g
    CB_CHECK_EQ(cc_found(cc_module({0x55, 0x8B, 0xEC, 0xB8, 0x02, 0x00, 0xE8, 0x37, 0x00, 0xC3}), ours), "");
});

CB_TEST("build.calls_compared.a_loop_that_is_not_there", [] {
    // do { g(); } while (h());
    const auto original = cc_module({0xE8, 0x3D, 0x00, 0xE8, 0x4A, 0x00, 0x0B, 0xC0, 0x75, 0xF6, 0xC3});
    const auto ours = cc_module({0xE8, 0x3D, 0x00, 0xE8, 0x4A, 0x00, 0xC3});
    CB_CHECK_EQ(cc_found(original, ours), "f: never g after h\n");
    CB_CHECK_EQ(cc_found(ours, original), "");
});

CB_TEST("build.calls_compared.a_loop_without_a_way_out", [] {
    const auto original = cc_module({0xE8, 0x3D, 0x00, 0xC3});
    const auto ours = cc_module({0xE8, 0x3D, 0x00, 0xEB, 0xFE});
    CB_CHECK_EQ(cc_found(original, ours), "f: goes round for ever at 1:0003, and calls nothing there\nf: never its end after g\n");
    CB_CHECK_EQ(cc_found(ours, ours), "");
});

CB_TEST("build.calls_compared.a_jump_through_a_register_is_not_followed", [] {
    const auto original = cc_module({0xFF, 0xE3});
    CB_CHECK_EQ(cc_found(original, original), "f not followed\n");
});
