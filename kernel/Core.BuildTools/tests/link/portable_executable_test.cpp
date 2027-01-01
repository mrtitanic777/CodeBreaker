// The PE file, read back.
#include "build/link/portable_executable.hpp"

#include <string>

#include "build/link/output.hpp"
#include "core/testing.hpp"
#include "small_coff.hpp"
#include "small_objects.hpp"

using namespace small_objects;

namespace {

constexpr std::uint32_t kPage = 0x1000;

struct Heads {
    std::uint32_t size = 0, first = 0;              // of the headers, and the address of the first section
    bool has_comment = false;
};

Heads heads(std::size_t stub_size, const std::string& comment) {
    Object o("a");
    o.defines("start", o.code("ONE", Bytes{0xC3}), 0);
    auto made = linked("format windows nt option start=start, headercomment='" + comment + "' ", {o.done()});
    made.program->begin_at(linking::first_address(*made.program, stub_size));
    const Bytes file = linking::portable_executable(*made.program, Bytes(stub_size), {}, 0);
    const std::uint32_t at = linking::number_at(file, 0x3C, 4);
    constexpr std::uint32_t kHeadersSize = 0x54, kSections = 0xF8, kAddress = 12;
    Heads h{linking::number_at(file, at + kHeadersSize, 4), linking::number_at(file, at + kSections + kAddress, 4)};
    h.has_comment = cb::as_text(file).substr(0, h.size).find(comment + '\0') != std::string_view::npos;
    return h;
}

}  // namespace

CB_TEST("link.pe.the_first_section_stands_behind_the_headers", [] {
    for (const std::size_t stub : {0x80u, 0xE00u, 0xF00u, 0x1000u, 0x9548u}) {
        const Heads h = heads(stub, "short");
        CB_CHECK(h.size > stub && h.first >= h.size);
        CB_CHECK_EQ(h.first % kPage, 0u);
        CB_CHECK(h.first - h.size < kPage);
    }
    CB_CHECK_EQ(heads(0x80, "short").first, kPage);
});

// LINK 2.50 says where code and data would be, also of a program that has none.
CB_TEST("link.pe.places_of_code_and_data_that_are_not_there", [] {
    constexpr std::uint32_t kCode = 0x2C, kData = 0x30;
    const auto places = [](const CoffObject& o) {
        auto made = linked("format windows nt dll option likelink32 ", {o.done()});
        made.program->begin_at(kPage);
        const Bytes file = linking::portable_executable(*made.program, Bytes(0x80), {}, 0);
        const std::uint32_t at = linking::number_at(file, 0x3C, 4);
        return std::pair{linking::number_at(file, at + kCode, 4), linking::number_at(file, at + kData, 4)};
    };
    CoffObject code, data;
    code.section(".text", CoffObject::kCode, Bytes(0x1001, std::uint8_t{0xC3}), 16);
    data.section(".data", CoffObject::kData, Bytes{1}, 16);
    CB_CHECK(places(code) == std::pair(kPage, 3 * kPage));
    CB_CHECK(places(data) == std::pair(kPage, kPage));
});

// A program without an address to adjust has one block without places and can be moved, a DLL and an EXE, as LINK 2.23, 2.50, 2.55 and 3.00 write it; with
// /FIXED it has no section and is marked. (Windows 95 did not load IMM32 without the section, when it had to move it.)
CB_TEST("link.pe.a_program_without_relocations_can_be_moved", [] {
    constexpr std::uint32_t kTraits = 0x16, kCount = 6, kRelocations = 0x78 + 5 * 8, kSections = 0xF8, kSectionHead = 40;
    CoffObject o;
    o.symbol("start", o.section(".text", CoffObject::kCode, Bytes{0xC3}, 16), 0);
    for (const std::string format : {"format windows nt dll ", "format windows nt "})
        for (const std::string like_link : {"", ", likelink32"})
            for (const bool is_fixed : {false, true}) {
                auto made = linked(format + "option start=start" + like_link + (is_fixed ? ", norelocs " : " "), {o.done()});
                made.program->begin_at(linking::first_address(*made.program, 0x80));
                const Bytes file = linking::portable_executable(*made.program, Bytes(0x80), {}, 0);
                const std::uint32_t at = linking::number_at(file, 0x3C, 4);
                CB_CHECK_EQ(linking::number_at(file, at + kTraits, 2) & 1, is_fixed ? 1u : 0u);
                CB_CHECK_EQ(linking::number_at(file, at + kRelocations + 4, 4), is_fixed ? 0u : 8u);
                const std::uint32_t sections = linking::number_at(file, at + kCount, 2);
                CB_CHECK_EQ(sections, is_fixed ? 1u : 2u);
                if (is_fixed) {
                    CB_CHECK_EQ(linking::number_at(file, at + kRelocations, 4), 0u);
                    continue;
                }
                const std::uint32_t last = at + kSections + (sections - 1) * kSectionHead;
                CB_CHECK(cb::as_text(file).substr(last, 6) == ".reloc");
                CB_CHECK_EQ(linking::number_at(file, last + 12, 4), linking::number_at(file, at + kRelocations, 4));
                const std::uint32_t block = linking::number_at(file, last + 20, 4);
                CB_CHECK_EQ(linking::number_at(file, block, 4), 0u);
                CB_CHECK_EQ(linking::number_at(file, block + 4, 4), 8u);
            }
});

CB_TEST("link.pe.variables_of_each_thread", [] {
    constexpr std::uint32_t kThreadData = 0x78 + 9 * 8;
    CoffObject o;
    const int code = o.section(".text", CoffObject::kCode, Bytes{0xB8, 0, 0, 0, 0, 0xC3}, 16);
    o.section(".tls", CoffObject::kData, Bytes{1, 2, 3, 4}, 4);
    const int variable = o.section(".tls$b", CoffObject::kData, Bytes{5, 6, 7, 8}, 4);
    const int table = o.section(".rdata", CoffObject::kData, Bytes(24), 4);
    o.symbol("start", code, 0);
    o.symbol("__tls_used", table, 0);
    o.refers(code, 1, o.symbol("_mine", variable, 0), CoffObject::kFromSection);
    const auto made = linked("format windows nt option rdata, likelink32, start=start ", {o.done()});
    const Bytes file = linking::portable_executable(*made.program, Bytes(0x80), {}, 0);
    const std::uint32_t at = linking::number_at(file, 0x3C, 4);
    CB_CHECK(linking::number_at(file, at + kThreadData, 4) != 0);
    CB_CHECK_EQ(linking::number_at(file, at + kThreadData + 4, 4), 24u);
    CB_CHECK(cb::as_text(file).find(std::string("\xB8\x04\0\0\0\xC3", 6)) != std::string_view::npos);
});

CB_TEST("link.pe.a_long_comment_stays_whole", [] {
    const Heads h = heads(0x80, std::string(0x300, 'x'));
    CB_CHECK(h.has_comment);
    CB_CHECK_EQ(h.size, 0x600u);
});
