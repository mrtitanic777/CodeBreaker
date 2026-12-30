#include "build/own_tools.hpp"

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

#include "core/error.hpp"
#include "core/fs.hpp"
#include "core/testing.hpp"
#include "core/testing_work.hpp"

using namespace cb;
namespace own_tools = cb::build::own_tools;
using Words = std::vector<std::string>;

namespace {

std::filesystem::path empty_folder(std::string_view name) {
    const std::filesystem::path path = testing::work_path("own-tools-test") / name;
    std::error_code error;
    std::filesystem::remove_all(path, error);
    std::filesystem::create_directories(path);
    return path;
}

}  // namespace

CB_TEST("own_tools.the_two_linkers_are_told_apart", [] {
    const std::filesystem::path dir = empty_folder("told-apart");
    fs::write_text(dir / "watcom.lnk", "# a program\nsys nt\nfile a.obj\n");
    fs::write_text(dir / "link.rsp", "/OUT:a.exe\na.obj\n");
    const auto is = [&](const Words& words) { return own_tools::are_directives(words, dir); };
    CB_CHECK(is({"system", "dos", "file", "a.obj"}));
    CB_CHECK(is({"FIL", "a.obj"}));
    CB_CHECK(is({"option quiet", "file a.obj"}));
    CB_CHECK(is({"@watcom.lnk"}));
    CB_CHECK(is({"@watcom"}));
    CB_CHECK(!is({"@link.rsp"}));
    CB_CHECK(!is({"/nologo", "a.obj"}));
    CB_CHECK(!is({"-out:a.exe", "a.obj"}));
    CB_CHECK(!is({"file.obj"}));
    CB_CHECK(!is({"main+file;"}));
    CB_CHECK(!is({}));
});

CB_TEST("own_tools.the_target_stands_first", [] {
    const own_tools::Call plain = own_tools::call_of(Words{"/c", "a.c"});
    CB_CHECK(!plain.has_target && plain.target == build::x86cc::Target::i386 && plain.arguments == (Words{"/c", "a.c"}));
    const own_tools::Call dos = own_tools::call_of(Words{"--target", "i86", "/c", "a.c"});
    CB_CHECK(dos.has_target && dos.target == build::x86cc::Target::i86 && dos.arguments == (Words{"/c", "a.c"}));
    CB_CHECK_THROWS_AS(UsageError, own_tools::call_of(Words{"--target", "z80"}));
    CB_CHECK_THROWS_AS(UsageError, own_tools::call_of(Words{"--target"}));
});

CB_TEST("own_tools.a_library_from_source_to_program", [] {
    if (!build::x86cc::available()) return;       // (the build tools are not in this system's kernel)
    const std::filesystem::path dir = empty_folder("library");
    fs::write_text(dir / "a.c", "int twice(int a) { return a * 2; }\n");
    fs::write_text(dir / "b.c", "int twice(int);\nint start(void) { return twice(21); }\n");
    const auto run = [&](own_tools::Tool tool, const Words& words) { return own_tools::run(tool, build::x86cc::Target::i386, words, dir, {}); };
    CB_CHECK_EQ(run(own_tools::Tool::Compiler, {"/c", "/Zl", "a.c", "b.c"}).exit_code, 0);
    CB_CHECK_EQ(run(own_tools::Tool::Librarian, {"/out:a.lib", "a.obj"}).exit_code, 0);
    CB_CHECK_EQ(run(own_tools::Tool::Linker, {"/entry:start", "/subsystem:console", "/out:b.exe", "b.obj", "a.lib"}).exit_code, 0);
    CB_CHECK(std::filesystem::exists(dir / "b.exe"));
    fs::write_text(dir / "d.def", "LIBRARY D\nEXPORTS\n twice\n");
    CB_CHECK_EQ(run(own_tools::Tool::ImportLibrarian, {"d.lib", "d.def"}).exit_code, 0);
    CB_CHECK(std::filesystem::exists(dir / "d.lib"));
    CB_CHECK_EQ(run(own_tools::Tool::Linker, {"none.obj"}).exit_code, 9);       // (as LINK 2.50's)
});
