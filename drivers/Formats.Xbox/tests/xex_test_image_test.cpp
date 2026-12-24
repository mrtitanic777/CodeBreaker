// Tests of the made-up Xbox 360 program (formats/xex_test_image.hpp): the XEX reader takes it as a title's XEX, its image is the PE
// written, and the PowerPC image reader finds its entry, its function and its import stub. The recompiler's contract test relies on
// all three (recompile/x360_real_test.cpp).

#include "formats/xex_test_image.hpp"

#include <algorithm>

#include "core/testing.hpp"
#include "formats/powerpc_image.hpp"
#include "formats/xex.hpp"
#include "formats/xex/src/basefile.h"
#include "formats/xex/src/xex_file.h"

namespace xt = cb::formats::xex_test;

CB_TEST("formats.xex_test_image.the_xex_reader_takes_it_as_a_title", [] {
    const cb::Bytes file = xt::xex();
    const ::xex::XexFile x = ::xex::XexFile::parse(std::vector<std::uint8_t>(file.begin(), file.end()));
    CB_CHECK_EQ(x.image_base().value_or(0), xt::kBase);
    CB_CHECK_EQ(x.entry_point().value_or(0), xt::kEntry);
    CB_CHECK_EQ(x.security().image_size, xt::kImageSize);
    CB_CHECK_EQ(x.security().load_address, xt::kBase);
    CB_CHECK(!x.is_encrypted());
    CB_CHECK_EQ(x.compression_type().value_or(0), 1);
    CB_CHECK(x.execution_id() && x.execution_id()->title_id == xt::kTitleId);
    CB_CHECK_EQ(x.import_libraries().size(), 1u);
    if (x.import_libraries().size() == 1) {
        const ::xex::ImportLibrary& lib = x.import_libraries()[0];
        CB_CHECK_EQ(lib.name, "xboxkrnl.exe");
        CB_CHECK(lib.records == std::vector<std::uint32_t>({xt::kSlot, xt::kStub}));
    }
    CB_CHECK_EQ(x.resources().size(), 1u);
    if (x.resources().size() == 1) {
        CB_CHECK_EQ(x.resources()[0].name, "43420001");
        CB_CHECK_EQ(x.resources()[0].address, xt::kSpa);
        CB_CHECK_EQ(x.resources()[0].size, static_cast<std::uint32_t>(xt::spa().size()));
    }
    // the image comes back as written, the size the header states
    const std::vector<std::uint8_t> image = ::xex::reconstruct_basefile(x);
    const cb::Bytes want = xt::image();
    CB_CHECK(image == std::vector<std::uint8_t>(want.begin(), want.end()));

    // CodeBreaker's own header reader agrees
    const cb::formats::xex::Header header = cb::formats::xex::parse_header(cb::ByteView(file));
    CB_CHECK_EQ(header.base.value_or(0), xt::kBase);
    CB_CHECK_EQ(header.entry.value_or(0), xt::kEntry);
    CB_CHECK(header.imports == std::vector<std::string>({"xboxkrnl.exe"}));
    CB_CHECK_EQ(cb::formats::xex::ids(cb::ByteView(file)).title_id, xt::kTitleId);
});

CB_TEST("formats.xex_test_image.the_powerpc_reader_finds_its_entry_function_and_import", [] {
    const cb::formats::powerpc_image::Image image = cb::formats::powerpc_image::Image::parse(xt::image(), std::nullopt, "default.exe");
    CB_CHECK_EQ(image.base(), xt::kBase);
    CB_CHECK_EQ(image.entry(), xt::kEntry);
    CB_CHECK(image.has_code());
    CB_CHECK(std::ranges::find(image.functions(), xt::kEntry) != image.functions().end());
    CB_CHECK_EQ(image.extents().size(), 1u);
    const auto stub = image.imports().find(xt::kStub);
    CB_CHECK(stub != image.imports().end() && stub->second == "import0_ord_131");
});
