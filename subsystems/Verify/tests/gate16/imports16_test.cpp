// Which imports a function of a 16-bit module names (gate16/imports16).
#include "verify/gate16/imports16.hpp"

#include "core/testing.hpp"

using namespace cb;
using namespace cb::verify::gate16;
namespace dsc = cb::decompile::describe;

// Every far call of an import in the module has its fix-up at the pointer of the instruction; the functions behind the call are found by their instructions alone.
CB_TEST("verify.imports16.a_function_names_the_imports_its_instructions_are_fixed_up_with", [] {
    const formats::ne::Module m = formats::ne::Module::open_file(testing::data_path("formats/testdata/lzexpand.dll"));
    const ImportSites sites(m);
    const formats::ne::Segment fourth = m.segments()[3];
    const ByteView code = m.data().subspan(fourth.file_offset, fourth.length);
    // (1B9h: call KERNEL.19, with a fix-up)
    CB_CHECK_EQ(static_cast<int>(code[0x1B9]), 0x9A);
    const auto call = [](std::int64_t at) {
        dsc::Insn i;
        i.address = at;
        i.size = 5;
        return i;
    };
    CB_CHECK(sites.of(4, {call(0x1B9)}) == (std::set<std::string>{"KERNEL.@19"}));
    CB_CHECK(sites.of(4, {call(0x1B9 - 5)}).empty());
    CB_CHECK(sites.of(99, {call(0x1B9)}).empty());
    CB_CHECK(sites.within(4, 0x1B9, 0x1BE) == (std::set<std::string>{"KERNEL.@19"}));
    CB_CHECK(sites.within(4, 0x1BB, 0x1BC).empty());
    CB_CHECK(sites.within(99, 0, 0x10000).empty());
});

CB_TEST("verify.imports16.an_import_of_ours_alone_is_foreign", [] {
    const std::set<std::string> original{"KERNEL.@19", "USER.@1"};
    CB_CHECK(!foreign_import({"USER.@1"}, original, {}));
    CB_CHECK(!foreign_import({}, {}, {}));
    CB_CHECK_EQ(foreign_import({"KERNEL.@621", "USER.@1"}, original, {0xD000}).value_or(""), "KERNEL.@621");
    // (__AHINCR for an 8, and beside __AHSHIFT)
    CB_CHECK_EQ(foreign_import({"KERNEL.@114"}, original, {7}).value_or(""), "KERNEL.@114");
    CB_CHECK(!foreign_import({"KERNEL.@114"}, original, {8}));
    CB_CHECK(!foreign_import({"KERNEL.@114"}, {"KERNEL.@113"}, {}));
});
