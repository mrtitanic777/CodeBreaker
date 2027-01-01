// Tests of what core/sys.hpp asks of the operating system for one caller each: the big stack, a new file, the system's name.
#include <cstdio>
#include <stdexcept>
#include <string>
#include <thread>

#include "core/fs.hpp"
#include "core/sys.hpp"
#include "core/testing.hpp"

namespace cb::sys {
namespace {

// Uses about `depth` kilobytes of stack.
int deep(int depth) {
    volatile char frame[1024];
    frame[0] = static_cast<char>(depth);
    return depth == 0 ? 0 : deep(depth - 1) + 1 + (frame[0] - static_cast<char>(depth));
}

// Where converted programs go: a folder that is there, or nothing.
CB_TEST("core.sys.the_desktop_is_a_folder_or_nothing", [] {
    const std::filesystem::path desktop = cb::sys::desktop();
    CB_CHECK(desktop.empty() || std::filesystem::is_directory(desktop));
});

CB_TEST("core.sys.a_run_with_its_own_stack_goes_deeper_than_a_thread_does", [] {
    int reached = 0;
    run_with_stack(std::size_t{64} << 20, [&] { reached = deep(20'000); });   // (about 20 MB: a thread has 1 to 8)
    CB_CHECK_EQ(reached, 20'000);
});

CB_TEST("core.sys.what_a_run_with_its_own_stack_throws_reaches_the_caller", [] {
    std::string said;
    const std::thread::id here = std::this_thread::get_id();
    bool own_thread = false;
    try {
        run_with_stack(std::size_t{4} << 20, [&] {
            own_thread = std::this_thread::get_id() != here;
            throw std::runtime_error("from below");
        });
    } catch (const std::runtime_error& e) {
        said = e.what();
    }
    CB_CHECK(own_thread);
    CB_CHECK_EQ(said, std::string("from below"));
});

CB_TEST("core.sys.create_file_empties_what_was_there_and_says_no_for_a_folder_that_is_not", [] {
    const fs::ScopedTempDir dir("cb-sys-file");
    const std::filesystem::path file = dir.path() / "\u00e9.bin";
    fs::write_text(file, "older and longer");
    std::FILE* f = create_file(file);
    CB_CHECK(f != nullptr);
    if (f != nullptr) {
        std::fwrite("a\n", 1, 2, f);
        std::fclose(f);
    }
    CB_CHECK_EQ(fs::read_file(file).size(), std::size_t{2});   // (bytes: no "\r\n")
    CB_CHECK(create_file(dir.path() / "no-such-folder" / "x") == nullptr);
});

CB_TEST("core.sys.the_system_has_a_name_a_version_and_a_machine", [] {
    const OsVersion os = os_version();
    CB_CHECK_EQ(os.name == "windows", kWindows);
    CB_CHECK(!os.version.empty() && !os.machine.empty());
    CB_CHECK(ui_language().find_first_of("_.@") == std::string::npos);
});

}  // namespace
}  // namespace cb::sys
