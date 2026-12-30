// LINK /EXEPACK from the object to the file (what a packed program is made of: exe_packing_test.cpp).
#include "small_objects.hpp"

#include <filesystem>
#include <string>
#include <string_view>

#include "build/own_compiler.hpp"
#include "core/fs.hpp"
#include "core/testing.hpp"
#include "core/testing_work.hpp"

using namespace small_objects;

CB_TEST("link.dos.a_packed_program", [] {
    const std::filesystem::path folder = cb::testing::work_path("link-packed-test");
    std::filesystem::create_directories(folder);
    const auto linked = [&](std::size_t zeros, std::string_view option) {
        Object o("a");
        Bytes code{0xB8, 0, 0x4C, 0xCD, 0x21};
        code.resize(code.size() + zeros);
        const int s = o.code("C", code);
        o.segment("STACK", "STACK", 0x100, Object::kStack);
        cb::fs::write_file(folder / "a.obj", o.done(s));
        return cb::build::tools::link_c(cb::build::tools::Bits::Sixteen, {"/NOLOGO", std::string(option), "a,a.exe,nul,;"}, folder);
    };
    constexpr std::size_t kHeader = 512, kPackedCode = 16, kMark = 14;
    CB_CHECK_EQ(linked(800, "/E").out, "");
    const Bytes program = cb::fs::read_file(folder / "a.exe");
    CB_CHECK_EQ(linking::number_at(program, kHeader + kPackedCode + kMark, 2), 0x4252u);
    const auto small = linked(20, "/EXEPACK");
    CB_CHECK_EQ(small.out, "LINK : fatal error L4050: file not suitable for /EXEPACK; relink without\n");
    CB_CHECK_EQ(small.exit_code, 2);
});
