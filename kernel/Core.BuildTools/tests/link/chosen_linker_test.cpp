// Our own linker links, says what it does not make, and leaves the link to x86link when that is asked for.
#include "small_objects.hpp"

#include <filesystem>
#include <string>
#include <system_error>
#include <vector>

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
bool is_ours(const stdfs::path& program) { return cb::fs::read_text(program).find("This needs ") != std::string::npos; }

// format: its words, for x86link takes an argument as one
std::vector<std::string> a_link(const std::vector<std::string>& format) {
    std::vector<std::string> all{"option", "quiet,nodefaultlibs", "name", "a.exe", "file", "a.obj", "format"};
    all.insert(all.end(), format.begin(), format.end());
    return all;
}

}  // namespace

CB_TEST("link.chosen.what_ours_does_not_make_is_said", [] {
    const stdfs::path here = folder();
    const auto said = [&](const std::vector<std::string>& arguments) {
        const auto run = cb::build::tools::link(arguments, here);
        CB_CHECK(run.exit_code != 0);
        CB_CHECK(!stdfs::exists(here / "a.exe"));
        return run.out + run.err;
    };
    const auto says = [](const std::string& text, const char* what) { return text.find(what) != std::string::npos; };
    CB_CHECK_EQ(said(a_link({"os2"})), "Error! E3099: CodeBreaker's linker does not make OS/2 programs. It makes programs for DOS, 16-bit Windows, Windows NT and 95, and VxD drivers\n");
    CB_CHECK(says(said(a_link({"novell", "nlm"})), "does not make NetWare modules"));
    CB_CHECK(says(said(a_link({"elf"})), "does not make ELF programs"));
    CB_CHECK(says(said(a_link({"phar"})), "does not make programs for Phar Lap's extender"));
    CB_CHECK(says(said(a_link({"raw", "hex"})), "does not make Intel HEX files"));
    CB_CHECK(says(said(a_link({"nonsense"})), "does not know nonsense"));
    CB_CHECK(says(said({"system", "netware_libc", "file", "a.obj"}), "does not make NetWare modules"));
    CB_CHECK(says(said({"debug", "dwarf", "format", "windows"}), "CodeView's form only"));
    CB_CHECK(says(said({"format", "dos", "begin", "section", "file", "a.obj", "end"}), "does not make overlays"));

    // x86link still makes them when it is asked for.
    CB_CHECK_EQ(cb::build::tools::link(a_link({"os2"}), here, {{"CB_WLINK", "x86link"}}).exit_code, 0);
    CB_CHECK(stdfs::exists(here / "a.exe"));
});

CB_TEST("link.chosen.ours_unless_x86link_is_asked_for", [] {
    const stdfs::path here = folder();
    cb::build::tools::link(a_link({"windows"}), here);
    CB_CHECK(is_ours(here / "a.exe"));
    stdfs::remove(here / "a.exe");
    cb::build::tools::link(a_link({"windows"}), here, {{"CB_WLINK", "x86link"}});
    CB_CHECK(stdfs::exists(here / "a.exe") && !is_ours(here / "a.exe"));
});
