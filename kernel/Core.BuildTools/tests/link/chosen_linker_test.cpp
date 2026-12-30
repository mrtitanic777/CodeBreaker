// Which linker links: our own, or x86link for what ours does not make.
#include "small_objects.hpp"

#include <filesystem>
#include <string>
#include <system_error>
#include <vector>

#include "build/link/linker.hpp"
#include "build/tools.hpp"
#include "core/fs.hpp"
#include "core/testing.hpp"
#include "core/testing_work.hpp"

using namespace small_objects;

namespace {

namespace stdfs = std::filesystem;

stdfs::path folder() {
    const stdfs::path path = cb::testing::work_path("chosen-linker-test");
    std::error_code error;
    stdfs::remove_all(path, error);
    stdfs::create_directories(path);
    Object o("a");
    const int code = o.segment("_TEXT", "CODE", 1);
    o.data(code, Bytes{0xC3});
    cb::fs::write_file(path / "a.obj", o.done(code));
    return path;
}

// The words of the DOS program in front.
bool is_ours(const stdfs::path& program) { return cb::fs::read_text(program).find("This needs Windows 16-bit") != std::string::npos; }

// format: its words, for x86link takes an argument as one
std::vector<std::string> a_link(const std::vector<std::string>& format) {
    std::vector<std::string> all{"option", "quiet,nodefaultlibs,osname='Windows 16-bit'", "name", "a.exe", "file", "a.obj", "format"};
    all.insert(all.end(), format.begin(), format.end());
    return all;
}

}  // namespace

CB_TEST("link.chosen.what_ours_does_not_make_is_left_to_x86link", [] {
    const stdfs::path here = folder();
    CB_CHECK(linking::understands(a_link({"windows"}), here));
    CB_CHECK(linking::understands({"format", "dos", "file", "@"}, here));
    for (const char* other : {"os2", "novell nlm", "elf", "nonsense"}) CB_CHECK(!linking::understands({"format", other}, here));
    CB_CHECK(!linking::understands({"system", "netware"}, here));
    CB_CHECK(!linking::understands({"format", "dos", "begin", "section", "file", "a.obj", "end"}, here));     // (overlays)

    CB_CHECK_EQ(cb::build::tools::link(a_link({"os2", "exe"}), here).exit_code, 0);
    CB_CHECK(stdfs::file_size(here / "a.exe") > 0);
});

CB_TEST("link.chosen.ours_unless_x86link_is_asked_for", [] {
    const stdfs::path here = folder();
    cb::build::tools::link(a_link({"windows"}), here);
    CB_CHECK(is_ours(here / "a.exe"));
    stdfs::remove(here / "a.exe");
    cb::build::tools::link(a_link({"windows"}), here, {{"CB_WLINK", "x86link"}});
    CB_CHECK(stdfs::exists(here / "a.exe") && !is_ours(here / "a.exe"));
});
