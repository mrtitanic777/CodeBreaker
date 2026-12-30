// The PE file, read back.
#include "build/link/portable_executable.hpp"

#include <string>

#include "build/link/output.hpp"
#include "core/testing.hpp"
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

CB_TEST("link.pe.a_long_comment_stays_whole", [] {
    const Heads h = heads(0x80, std::string(0x300, 'x'));
    CB_CHECK(h.has_comment);
    CB_CHECK_EQ(h.size, 0x600u);
});
