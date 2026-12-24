// Tests of the folder an in-process tool works in (tool_folder.hpp): the compiler and the linker open their files in the folder
// of their run and never move the process's working folder, so two threads can run them in two folders at once.
#include "build/tool_folder.hpp"

#include <atomic>
#include <chrono>
#include <format>
#include <functional>
#include <iostream>
#include <map>
#include <string>
#include <thread>
#include <vector>

#include "build/tool_folder_scope.hpp"
#include "build/x86cc/x86cc.hpp"
#include "build/x86link/x86link.hpp"
#include "core/fs.hpp"
#include "core/testing.hpp"
#include "formats/ne.hpp"

namespace cb::build {
namespace {

namespace stdfs = std::filesystem;
namespace tf = tool_folder;

// A folder of its own for a test, new and empty.
stdfs::path fresh(const std::string& name) {
    const stdfs::path folder = testing::data_path("../work/tool-folder-test") / name;
    std::error_code ec;
    stdfs::remove_all(folder, ec);
    stdfs::create_directories(folder);
    return folder;
}

CB_TEST("build.tool_folder.names_are_made_absolute_against_the_run", [] {
    CB_CHECK_EQ(tf::resolve("a.obj"), std::string("a.obj"));   // (outside a run: as given)
    {
        const tf::Scope in("C:\\work\\one");
        CB_CHECK_EQ(tf::resolve("a.obj"), std::string("C:\\work\\one\\a.obj"));
        CB_CHECK_EQ(tf::resolve("sub\\a.obj"), std::string("C:\\work\\one\\sub\\a.obj"));
        CB_CHECK_EQ(tf::resolve("D:\\x\\a.obj"), std::string("D:\\x\\a.obj"));
        CB_CHECK_EQ(tf::resolve("\\x\\a.obj"), std::string("\\x\\a.obj"));
        CB_CHECK_EQ(tf::resolve("//server/x"), std::string("//server/x"));
        char buffer[64];
        CB_CHECK_EQ(std::string(tf::current_folder(buffer, sizeof(buffer))), std::string("C:\\work\\one"));
        CB_CHECK(tf::current_folder(buffer, 4) == nullptr);   // (does not fit)
        {
            const tf::Scope inner("C:\\work\\two");
            CB_CHECK_EQ(tf::resolve("a.obj"), std::string("C:\\work\\two\\a.obj"));
        }
        CB_CHECK_EQ(tf::resolve("a.obj"), std::string("C:\\work\\one\\a.obj"));   // (given back)
    }
    CB_CHECK_EQ(tf::resolve("a.obj"), std::string("a.obj"));
});

CB_TEST("build.tool_folder.each_thread_has_its_own_folder", [] {
    std::string seen_one, seen_two;
    std::atomic<int> inside{0};
    std::atomic<int> done{0};
    auto run = [&](const char* folder, std::string& seen) {
        const tf::Scope in(folder);
        inside.fetch_add(1);
        while (inside.load() < 2) std::this_thread::yield();   // (both are inside their scope now)
        seen = tf::resolve("f.c");
        done.fetch_add(1);
        while (done.load() < 2) std::this_thread::yield();   // (and neither leaves before the other has looked)
    };
    std::thread a(run, "C:\\one", std::ref(seen_one));
    std::thread b(run, "C:\\two", std::ref(seen_two));
    a.join();
    b.join();
    CB_CHECK_EQ(seen_one, std::string("C:\\one\\f.c"));
    CB_CHECK_EQ(seen_two, std::string("C:\\two\\f.c"));
});

// What one compile of `source` in `folder` gives.
struct Compiled {
    int exit_code = -1;
    std::string err;
};

Compiled compile_in(const stdfs::path& folder) {
    const x86cc::Run r = x86cc::compile(x86cc::Target::i386, {"-zq", "-s", "-bt=nt", "-fo=t.obj", "t.c"}, folder);
    return {r.exit_code, r.err};
}

CB_TEST("build.tool_folder.compiles_in_two_folders_on_two_threads_leave_the_working_folder_alone", [] {
    if (!x86cc::available()) return;
    const stdfs::path one = fresh("cc-one");
    const stdfs::path two = fresh("cc-two");
    fs::write_text(one / "t.c", "int f(int a) { return a + 1; }\n");
    fs::write_text(two / "t.c", "int f(int a) { return a * 77; }\n");

    const stdfs::path before = stdfs::current_path();
    std::atomic<bool> running{true};
    std::atomic<bool> moved{false};
    std::thread watcher([&] {   // another thread of the process, using the working folder as it is
        while (running.load()) {
            std::error_code ec;
            if (stdfs::current_path(ec) != before) moved = true;
            std::this_thread::sleep_for(std::chrono::microseconds(100));
        }
    });
    Compiled first, second;
    std::thread a([&] { for (int i = 0; i < 20; ++i) first = compile_in(one); });
    std::thread b([&] { for (int i = 0; i < 20; ++i) second = compile_in(two); });
    a.join();
    b.join();
    running = false;
    watcher.join();

    CB_CHECK(!moved.load());
    CB_CHECK(stdfs::current_path() == before);
    CB_CHECK_EQ(first.exit_code, 0);
    CB_CHECK_EQ(second.exit_code, 0);
    CB_CHECK(stdfs::is_regular_file(one / "t.obj"));
    CB_CHECK(stdfs::is_regular_file(two / "t.obj"));
    CB_CHECK(!stdfs::exists(before / "t.obj"));
    CB_CHECK(fs::read_file(one / "t.obj") != fs::read_file(two / "t.obj"));   // (each object is of its own folder's source)
    std::error_code ec;
    stdfs::remove_all(one, ec);
    stdfs::remove_all(two, ec);
});

// GDI's four segments of 32-bit code: Windows' loader makes a 32-bit descriptor for a segment whose flags hold 2000h.
CB_TEST("build.tool_folder.a_segment_of_32_bit_code_is_marked_so_in_a_windows_module", [] {
    if (!x86cc::available() || !x86link::available()) return;
    std::error_code ec;
    const stdfs::path folder = fresh("ln-use32");
    for (const char* n : {"1", "2"}) {
        fs::write_text(folder / (std::string("f") + n + ".c"), std::format("int __far f{}(int a) {{ return a + {}; }}\n", n, n));
        const x86cc::Run r = x86cc::compile(x86cc::Target::i86, {"-zq", "-s", "-ml", "-bt=windows", "-zl", std::format("-nt=CODE{}", n),
                                                                 std::format("-fo=f{}.obj", n), std::format("f{}.c", n)}, folder);
        CB_CHECK_EQ(r.exit_code, 0);
    }
    fs::write_text(folder / "t.lnk", "format windows dll\nname t.dll\noption quiet, nodefaultlibs, packcode=1, start=f1_\nfile f1.obj\nfile f2.obj\n"
                                     "segment 'CODE1' preload moveable discardable\nsegment 'CODE2' preload moveable discardable use32\n");
    const auto linked = x86link::link({"@t.lnk"}, folder, {});
    CB_CHECK_EQ(linked.exit_code, 0);
    CB_CHECK(stdfs::is_regular_file(folder / "t.dll"));
    const formats::ne::Module made = formats::ne::Module::open_file(folder / "t.dll");
    CB_CHECK(made.segments().size() >= 2);
    CB_CHECK_EQ(made.segments()[0].flags & 0x3000, 0x1000);
    CB_CHECK_EQ(made.segments()[1].flags & 0x3000, 0x3000);
    stdfs::remove_all(folder, ec);
});

CB_TEST("build.tool_folder.links_in_two_folders_on_two_threads_leave_the_working_folder_alone", [] {
    if (!x86cc::available() || !x86link::available()) return;
    std::error_code ec;
    const stdfs::path watcom = stdfs::absolute(testing::data_path("../toolchains/openwatcom/rel")).lexically_normal();
    if (!stdfs::is_regular_file(watcom / "binnt64" / "wlink.lnk", ec)) {
        throw cb::testing::Skipped("needs OpenWatcom (" + fs::to_text(watcom) + ")");
    }
    const stdfs::path one = fresh("ln-one");
    const stdfs::path two = fresh("ln-two");
    fs::write_text(one / "t.c", "int f(int a) { return a + 1; }\n");
    fs::write_text(two / "t.c", "int f(int a) { return a * 77; }\n");
    CB_CHECK_EQ(compile_in(one).exit_code, 0);
    CB_CHECK_EQ(compile_in(two).exit_code, 0);

    const stdfs::path before = stdfs::current_path();
    std::atomic<bool> running{true};
    std::atomic<bool> moved{false};
    std::thread watcher([&] {
        while (running.load()) {
            std::error_code e;
            if (stdfs::current_path(e) != before) moved = true;
            std::this_thread::sleep_for(std::chrono::microseconds(100));
        }
    });
    const std::vector<std::string> args = {"format", "raw", "bin", "option", "quiet", "option", "nodefaultlibs", "file", "t.obj", "name", "t.bin"};
    const std::map<std::string, std::string> environment = {{"WATCOM", fs::to_text(watcom)}};
    int first = -1, second = -1;
    std::thread a([&] { for (int i = 0; i < 10; ++i) first = x86link::link(args, one, environment).exit_code; });
    std::thread b([&] { for (int i = 0; i < 10; ++i) second = x86link::link(args, two, environment).exit_code; });
    a.join();
    b.join();
    running = false;
    watcher.join();

    CB_CHECK(!moved.load());
    CB_CHECK(stdfs::current_path() == before);
    CB_CHECK_EQ(first, 0);
    CB_CHECK_EQ(second, 0);
    CB_CHECK(stdfs::is_regular_file(one / "t.bin"));
    CB_CHECK(stdfs::is_regular_file(two / "t.bin"));
    CB_CHECK(!stdfs::exists(before / "t.bin"));
    CB_CHECK(fs::read_file(one / "t.bin") != fs::read_file(two / "t.bin"));
    stdfs::remove_all(one, ec);
    stdfs::remove_all(two, ec);
});

}  // namespace
}  // namespace cb::build
