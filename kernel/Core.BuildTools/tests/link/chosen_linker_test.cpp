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

// A program that calls `helper_`, which a library in a folder of its own has.
CB_TEST("link.chosen.libraries_are_found_in_the_folders_of_LIB", [] {
    const stdfs::path here = folder();
    Object caller("main");
    const int text = caller.segment("_TEXT", "CODE", 4);
    const int helper = caller.external("helper_");
    caller.data(text, Bytes{0xE8, 0, 0, 0xC3});
    constexpr int kOffset16 = 1;
    caller.refers(1, kOffset16, helper, true);
    cb::fs::write_file(here / "main.obj", caller.done(text));
    Object called("helper");
    const int code = called.segment("_TEXT", "CODE", 1);
    called.defines("helper_", code, 0);
    called.data(code, Bytes{0xC3});
    stdfs::create_directories(here / "lib");
    cb::fs::write_file(here / "lib" / "windows.lib", library({called.done()}));
    cb::fs::write_file(here / "called.obj", called.done());

    const std::map<std::string, std::string> folders{{"LIB", "nowhere;" + cb::fs::to_text(here / "lib")}};
    const std::vector<std::string> named{"format", "windows", "name", "a.exe", "file", "main.obj", "library", "windows"};
    const auto found = cb::build::tools::link(named, here, folders);
    CB_CHECK_EQ(found.exit_code, 0);
    CB_CHECK(found.err.find("helper_") == std::string::npos);
    // (the libraries of a system need no naming)
    const auto system = cb::build::tools::link({"system", "windows", "name", "a.exe", "file", "main.obj"}, here, folders);
    CB_CHECK_EQ(system.exit_code, 0);
    CB_CHECK(system.err.find("helper_") == std::string::npos);
    // Without the folder: what is missing is said, though undefined names are allowed; of the system's own libraries nothing.
    const auto missing = cb::build::tools::link({"system", "windows", "option", "undefsok", "name", "a.exe", "file", "main.obj", "library", "other"}, here);
    CB_CHECK_EQ(missing.exit_code, 0);
    CB_CHECK(missing.err.find("Warning! W1008: cannot open other.lib : No such file or directory\n") != std::string::npos);
    CB_CHECK(missing.err.find("windows.lib") == std::string::npos);
    // Nor of one that is optional, nor when no name is looked for there.
    const auto optional = cb::build::tools::link({"format", "windows", "option", "undefsok", "name", "a.exe", "file", "main.obj", "optlib", "other"}, here);
    CB_CHECK(optional.err.find("helper_") != std::string::npos && optional.err.find("W1008") == std::string::npos);
    const auto before = cb::build::tools::link({"format", "windows", "name", "a.exe", "file", "main.obj", "library", "other,windows"}, here, folders);
    CB_CHECK(before.exit_code == 0 && before.err.find("W1008") != std::string::npos);
    const auto behind = cb::build::tools::link({"format", "windows", "name", "a.exe", "file", "main.obj", "library", "windows,other"}, here, folders);
    CB_CHECK(behind.exit_code == 0 && behind.err.find("W1008") == std::string::npos);
    const auto alone = cb::build::tools::link({"format", "windows", "name", "a.exe", "file", "called.obj", "library", "other"}, here);
    CB_CHECK(alone.err.find("W1008") == std::string::npos);
});
