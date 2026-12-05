// Tests of the module image (formats/x360_module_image.hpp) on the made-up title (formats/xex_test_image.hpp).

#include "formats/x360_module_image.hpp"

#include "core/error.hpp"
#include "core/testing.hpp"
#include "formats/xex_test_image.hpp"

namespace xt = cb::formats::xex_test;
namespace xi = cb::formats::x360image;

CB_TEST("formats.x360_module_image.a_title_has_what_its_loader_reads", [] {
    const xi::ModuleImage m = xi::from_xex_bytes(xt::xex());
    CB_CHECK_EQ(m.image_base, xt::kBase);
    CB_CHECK_EQ(m.image_size, xt::kImageSize);
    CB_CHECK_EQ(m.entry_point, xt::kEntry);
    CB_CHECK_EQ(m.default_stack_size, 0x40000u);
    CB_CHECK_EQ(m.title_id, xt::kTitleId);
    CB_CHECK(m.image == xt::image());
    CB_CHECK(m.header.size() > 0x18 && m.header[0] == 'X' && m.header[3] == '2');
    // the stub's two records merge into one import: the slot (type 0) and the thunk
    CB_CHECK_EQ(m.imports.size(), 1u);
    if (m.imports.size() == 1) {
        CB_CHECK_EQ(m.imports[0].library, "xboxkrnl.exe");
        CB_CHECK_EQ(m.imports[0].ordinal, xt::kOrdinal);
        CB_CHECK_EQ(m.imports[0].slot, xt::kSlot);
        CB_CHECK_EQ(m.imports[0].thunk, xt::kStub);
    }
    CB_CHECK(m.exports.empty());
    CB_CHECK_EQ(m.resources.size(), 1u);
    if (m.resources.size() == 1) CB_CHECK(m.resources[0] == (xi::Resource{"43420001", xt::kSpa, static_cast<std::uint32_t>(xt::spa().size())}));
});

CB_TEST("formats.x360_module_image.written_and_read_back_it_is_the_same", [] {
    xi::ModuleImage m = xi::from_xex_bytes(xt::xex());
    m.exports[5] = 0x82001000;
    m.tls_slots = 4;
    const cb::Bytes file = xi::write(m);
    CB_CHECK(xi::read(file) == m);
    // damage: a short file, another magic, another version, bytes after the image
    CB_CHECK_THROWS_AS(cb::FormatError, xi::read(cb::ByteView(file).first(file.size() - 1)));
    cb::Bytes bad = file;
    bad[0] = 'X';
    CB_CHECK_THROWS_AS(cb::FormatError, xi::read(bad));
    bad = file;
    bad[8] = 9;
    CB_CHECK_THROWS_AS(cb::FormatError, xi::read(bad));
    bad = file;
    bad.push_back(0);
    CB_CHECK_THROWS_AS(cb::FormatError, xi::read(bad));
});
