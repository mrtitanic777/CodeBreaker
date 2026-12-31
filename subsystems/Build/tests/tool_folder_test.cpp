// Tests of the folder an in-process tool works in (tool_folder.hpp): the compiler and the linker open their files in the folder
// of their run and never move the process's working folder, so two threads can run them in two folders at once.
#include "build/tool_folder.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <format>
#include <functional>
#include <iostream>
#include <map>
#include <string>
#include <thread>
#include <vector>

#include "build/own_front.hpp"
#include "build/own_tools.hpp"
#include "build/tool_folder_scope.hpp"
#include "build/x86cc/x86cc.hpp"
#include "build/period_link.hpp"
#include "core/crypto.hpp"
#include "core/dos_name.hpp"
#include "core/fs.hpp"
#include "core/testing.hpp"
#include "core/testing_work.hpp"
#include "core/tools.hpp"
#include "formats/ne.hpp"

namespace cb::build {
namespace {

namespace stdfs = std::filesystem;
namespace tf = tool_folder;

// A folder of its own for a test, new and empty.
stdfs::path fresh(const std::string& name) {
    const stdfs::path folder = testing::work_path("tool-folder-test") / name;
    std::error_code ec;
    stdfs::remove_all(folder, ec);
    stdfs::create_directories(folder);
    return folder;
}

CB_TEST("build.tool_folder.names_are_made_absolute_against_the_run", [] {
    CB_CHECK_EQ(tf::resolve("a.obj"), fs::dos_name("a.obj"));   // (outside a run: as given)
    {
        const tf::Scope in("C:\\work\\one");
        CB_CHECK_EQ(tf::resolve("a.obj"), fs::dos_name("C:\\work\\one\\a.obj"));
        CB_CHECK_EQ(tf::resolve("sub\\a.obj"), fs::dos_name("C:\\work\\one\\sub\\a.obj"));
        CB_CHECK_EQ(tf::resolve("D:\\x\\a.obj"), fs::dos_name("D:\\x\\a.obj"));
        CB_CHECK_EQ(tf::resolve("\\x\\a.obj"), fs::dos_name("\\x\\a.obj"));
        CB_CHECK_EQ(tf::resolve("//server/x"), fs::dos_name("//server/x"));
        char buffer[64];
        CB_CHECK_EQ(std::string(tf::current_folder(buffer, sizeof(buffer))), std::string("C:\\work\\one"));
        CB_CHECK(tf::current_folder(buffer, 4) == nullptr);   // (does not fit)
        {
            const tf::Scope inner("C:\\work\\two");
            CB_CHECK_EQ(tf::resolve("a.obj"), fs::dos_name("C:\\work\\two\\a.obj"));
        }
        CB_CHECK_EQ(tf::resolve("a.obj"), fs::dos_name("C:\\work\\one\\a.obj"));   // (given back)
    }
    CB_CHECK_EQ(tf::resolve("a.obj"), fs::dos_name("a.obj"));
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
    CB_CHECK_EQ(seen_one, fs::dos_name("C:\\one\\f.c"));
    CB_CHECK_EQ(seen_two, fs::dos_name("C:\\two\\f.c"));
});

// What one compile of `source` in `folder` gives.
struct Compiled {
    int exit_code = -1;
    std::string err;
};

Compiled compile_in(const stdfs::path& folder) {
    const ToolOutcome r = own_front::compile_as_cl(Processor::i386, {"/c", "/NF", "/Zl", "/Ox", "t.c"}, folder);
    return {r.exit_code, r.out};
}

// A file of a 16-bit program with far code and data, its code in `segment` (none: the segment has the file's name).
void compile_large(const stdfs::path& folder, const std::string& name, const std::string& segment = "") {
    std::vector<std::string> arguments = {"/c", "/NF", "/Zl", "/AL", "/Oxs", "/Gs"};
    if (!segment.empty()) arguments.push_back("/NT" + segment);
    arguments.push_back(name + ".c");
    const ToolOutcome r = own_front::compile_as_cl(Processor::i86, arguments, folder);
    CB_CHECK_EQ(std::to_string(r.exit_code) + r.out, "0" + name + ".c\n");
}

CB_TEST("build.tool_folder.compiles_in_two_folders_on_two_threads_leave_the_working_folder_alone", [] {
    if (!own_tools::available()) return;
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
    if (!own_tools::available() || !period_link::available()) return;
    std::error_code ec;
    const stdfs::path folder = fresh("ln-use32");
    for (const char* n : {"1", "2"}) {
        fs::write_text(folder / (std::string("f") + n + ".c"), std::format("int __far f{}(int a) {{ return a + {}; }}\n", n, n));
        compile_large(folder, std::string("f") + n, std::string("CODE") + n);
    }
    fs::write_text(folder / "t.lnk", "format windows dll\nname t.dll\noption quiet, nodefaultlibs, packcode=1, start=_f1\nfile f1.obj\nfile f2.obj\n"
                                     "segment 'CODE1' preload moveable discardable\nsegment 'CODE2' preload moveable discardable use32\n");
    const auto linked = period_link::link({"@t.lnk"}, folder, {});
    CB_CHECK_EQ(linked.exit_code, 0);
    CB_CHECK(stdfs::is_regular_file(folder / "t.dll"));
    const formats::ne::Module made = formats::ne::Module::open_file(folder / "t.dll");
    CB_CHECK(made.segments().size() >= 2);
    CB_CHECK_EQ(made.segments()[0].flags & 0x3000, 0x1000);
    CB_CHECK_EQ(made.segments()[1].flags & 0x3000, 0x3000);
    stdfs::remove_all(folder, ec);
});

// As Microsoft's linker does it: one record for each function called, however often, and the places in a chain.
CB_TEST("build.tool_folder.the_calls_of_one_imported_function_are_one_relocation", [] {
    if (!own_tools::available() || !period_link::available()) return;
    std::error_code ec;
    const stdfs::path folder = fresh("ln-chain");
    fs::write_text(folder / "t.c", "extern int __far __pascal ONE(int);\nextern int __far __pascal TWO(int);\nextern int __far __pascal NAMED(int);\n"
                                   "int __far f(int a) { return ONE(1) + TWO(2) + ONE(a) + NAMED(3) + ONE(4) + NAMED(a); }\n");
    compile_large(folder, "t");
    fs::write_text(folder / "t.lnk", "format windows dll\nname t.dll\noption quiet, nodefaultlibs, start=_f, selectorfixups\nfile t.obj\n"
                                     "import ONE KERNEL.1\nimport TWO KERNEL.2\nimport NAMED KERNEL.NAMED\n");
    CB_CHECK_EQ(period_link::link({"@t.lnk"}, folder, {}).exit_code, 0);
    const formats::ne::Module made = formats::ne::Module::open_file(folder / "t.dll");
    const formats::ne::Segment code = made.segments().at(0);
    const ByteView file = made.data();
    const auto word = [&](std::size_t at) { return static_cast<std::size_t>(file[at]) | static_cast<std::size_t>(file[at + 1]) << 8; };
    const std::size_t records = code.file_offset + code.length;
    CB_CHECK_EQ(word(records), std::size_t{3});
    std::vector<std::size_t> places;
    for (std::size_t n = 0; n < word(records); ++n) {
        std::size_t count = 1;
        for (std::size_t at = word(records + 2 + 8 * n + 2); word(code.file_offset + at) != 0xFFFF && count < 10; ++count) at = word(code.file_offset + at);
        places.push_back(count);
    }
    std::sort(places.begin(), places.end());
    CB_CHECK(places == (std::vector<std::size_t>{1, 2, 3}));
    stdfs::remove_all(folder, ec);
});

// The same for the module's own functions, called through the entry table (LZEXPAND's far calls) and by name of a segment.
CB_TEST("build.tool_folder.the_calls_of_one_function_in_a_movable_segment_are_one_relocation", [] {
    if (!own_tools::available() || !period_link::available()) return;
    std::error_code ec;
    const stdfs::path folder = fresh("ln-chain-own");
    fs::write_text(folder / "t.c", "int __far two(int a) { return a + 2; }\nint __far three(int a) { return a + 3; }\n");
    fs::write_text(folder / "u.c", "extern int __far two(int);\nextern int __far three(int);\nint __far f(int a) { return two(1) + three(2) + two(a) + two(3); }\n");
    for (const std::string name : {"t", "u"}) compile_large(folder, name, name + "_text");
    fs::write_text(folder / "t.lnk", "format windows dll\nname t.dll\noption quiet, nodefaultlibs, start=_f, packcode=1\nsegment type code moveable\nfile t.obj\nfile u.obj\n");
    CB_CHECK_EQ(period_link::link({"@t.lnk"}, folder, {}).exit_code, 0);
    const formats::ne::Module made = formats::ne::Module::open_file(folder / "t.dll");
    std::map<std::uint32_t, std::size_t> calls;   // {the function's offset in the first segment: the places that call it}
    const formats::ne::Segment caller = made.segments().at(1);
    const std::vector<formats::ne::Relocation> records = made.relocations(caller);
    CB_CHECK_EQ(records.size(), std::size_t{2});
    for (const formats::ne::Relocation& r : records) {
        const auto* own = std::get_if<formats::ne::InternalRef>(&r.target);
        CB_CHECK(own != nullptr && own->segment == 0xFF);
        std::size_t count = 1;
        const ByteView code = made.data().subspan(caller.file_offset, caller.length);
        for (std::size_t at = r.offset; (code[at] | code[at + 1] << 8) != 0xFFFF && count < 10; ++count) {
            at = static_cast<std::size_t>(code[at]) | static_cast<std::size_t>(code[at + 1]) << 8;
            CB_CHECK_EQ(static_cast<int>(code[at - 1]), 0x9A);
        }
        ++calls[static_cast<std::uint32_t>(count)];
    }
    CB_CHECK(calls == (std::map<std::uint32_t, std::size_t>{{1, 1}, {3, 1}}));
    stdfs::remove_all(folder, ec);
});

// A far call within one segment becomes a near one, unless the near one would reach its target only across the end of the 64 KB: QEMU without a
// hypervisor pushes a wrong return address there, and the Setup of Windows 95 stopped in SYSDETMG.
CB_TEST("build.tool_folder.a_call_across_the_end_of_the_segment_stays_far", [] {
    if (!own_tools::available() || !period_link::available()) return;
    std::error_code ec;
    const stdfs::path folder = fresh("ln-wrap");
    const std::vector<std::pair<std::string, std::string>> sources = {
        {"first", "int __far first(int a) { return a + 1; }\n"},
        {"pad", "char __based(__segname(\"_CODE\")) pad[60000] = {1};\n"},
        {"near", "int __far beside(int a) { return a + 2; }\n"},
        {"last", "extern int __far first(int); extern int __far beside(int);\nint __far last(int a) { return first(a) ^ beside(a); }\n"}};
    std::string script = "format windows dll\nname t.dll\noption quiet, nodefaultlibs, map, packcode=0, start=_first\n";
    for (const auto& [name, text] : sources) {
        fs::write_text(folder / (name + ".c"), text);
        compile_large(folder, name, "CODE1");
        script += "file " + name + ".obj\n";
    }
    fs::write_text(folder / "t.lnk", script);
    CB_CHECK_EQ(period_link::link({"@t.lnk"}, folder, {}).exit_code, 0);
    const Bytes image = fs::read_file(folder / "t.dll");
    const formats::ne::Module made = formats::ne::Module::open_file(folder / "t.dll");
    CB_CHECK(made.segments()[0].length > 60000);
    const auto count = [&](std::string_view bytes) {
        std::size_t n = 0;
        for (std::size_t at = 0; (at = as_text(image).find(bytes, at)) != std::string_view::npos; ++at) ++n;
        return n;
    };
    CB_CHECK_EQ(count("\x9A"), 1u);                      // (the call of first)
    CB_CHECK_EQ(count("\x0E\xE8") + count("\x0E\x3E\xE8"), 1u);   // (the call of beside)
    stdfs::remove_all(folder, ec);
});

// Of two far calls in a row that become near ones the linker writes over the NOP between them; the last call of another segment, at an offset that happens to
// fit, has left no NOP before this one. (PROGMAN's MOVEITEMDLGPROC lost the `push di` before a call)
CB_TEST("build.tool_folder.a_near_call_made_of_a_far_one_leaves_the_instruction_before_it", [] {
    if (!own_tools::available() || !period_link::available()) return;
    std::error_code ec;
    const stdfs::path folder = fresh("ln-row");
    const auto compile = [&](const std::string& name, const std::string& segment, const std::string& text) {
        fs::write_text(folder / (name + ".c"), text);
        compile_large(folder, name, segment);
    };
    compile("one", "ONE", "int __far one(int a) { return a + 1; }\n");
    compile("room", "ONE", "char __based(__segname(\"_CODE\")) room[40] = {1};\n");
    compile("asks", "ONE", "extern int __far one(int);\nint __far asks(int a) { return one(a) + 1; }\n");
    compile("two", "TWO", "int __far __pascal two(int a) { return a + 2; }\n");
    compile("gives", "TWO", "extern int __far __pascal two(int);\nint __far gives(int a) { return two(-a) + 1; }\n");   // (-a: the call is at an odd address)
    fs::write_text(folder / "t.lnk", "format windows dll\nname t.dll\noption quiet, nodefaultlibs, map, packcode=0, start=_one\n"
                                     "file one.obj\nfile room.obj\nfile asks.obj\nfile two.obj\nfile pad.obj\nfile gives.obj\n");
    std::size_t near_calls = 0;
    for (int bytes = 1; bytes <= 48; ++bytes) {   // (at one of them the second call is 5 bytes past the first's offset)
        compile("pad", "TWO", "char __based(__segname(\"_CODE\")) pad[" + std::to_string(bytes) + "] = {1};\n");
        CB_CHECK_EQ(period_link::link({"@t.lnk"}, folder, {}).exit_code, 0);
        const Bytes image = fs::read_file(folder / "t.dll");
        const std::string_view all = as_text(image);
        for (std::size_t at = 0; (at = all.find("\x0E\x3E\xE8", at)) != std::string_view::npos; ++at) {
            ++near_calls;
            CB_CHECK(at > 0 && all[at - 1] != '\x36');
        }
    }
    CB_CHECK(near_calls > 0);
    stdfs::remove_all(folder, ec);
});

// The compilers and the linker make the same bytes on every system: these were made on Windows. (An edit to them that changes what they
// make changes these too, on every system alike.)
// (Goes with OpenWatcom's compilers: of ours the lists of agreements say the same on every system, compiler_compare.what_agreed_...)
CB_TEST("build.tool_folder.the_same_source_makes_the_same_program_on_every_system", [] {
    if (!x86cc::available() || !period_link::available()) return;
    std::error_code ec;
    const stdfs::path folder = fresh("same");
    fs::write_text(folder / "Shared.H", "#define BIAS 0x80000001UL\n");
    fs::write_text(folder / "t.c",
                   "#include \"shared.h\"\nstatic const char *words[] = {\"one\", \"two\", \"three\"};\ndouble scale = 1.0 / 3.0;\n"
                   "unsigned long hash(const char *s, long n) { unsigned long h = BIAS; while (n-- > 0) h = (h << 5) + (h >> 27) + *s++; return h; }\n"
                   "long pick(int i, long d) { switch (i) { case 0: return d / 7; case 1: return d % 1000L; case 2: return -d >> 3; case 9: return "
                   "hash(words[d % 3], 3); } return i * 1.5; }\nint start(int a) { return (int)pick(a, a * 100000L) + (int)(scale * a); }\n");
    const auto made = [&](x86cc::Target target, std::vector<std::string> cflags, std::vector<std::string> format) {
        cflags.insert(cflags.end(), {"-zq", "-zl", "-ox", "-fpi87", "-fo=t.obj", "t.c"});
        CB_CHECK_EQ(x86cc::compile(target, cflags, folder).exit_code, 0);
        format.insert(format.end(), {"option", "quiet,nodefaultlibs,start=start_,undefsok,map", "file", "T.OBJ", "name", "t.exe"});
        period_link::link(format, folder);
        Bytes image = fs::read_file(folder / "t.exe");
        if (const std::size_t pe = as_text(image).find(std::string_view("PE\0\0", 4)); pe < image.size() - 12)
            std::fill_n(image.begin() + static_cast<std::ptrdiff_t>(pe) + 8, 4, std::uint8_t{0});   // (when it was linked)
        const auto digest = crypto::sha256(image);
        const Bytes map = fs::read_file(folder / "t.map");
        CB_CHECK(as_text(map).find("\r\n") != std::string_view::npos);
        return crypto::to_hex(ByteView(digest.data(), digest.size())).substr(0, 16);
    };
    CB_CHECK_EQ(made(x86cc::Target::i386, {"-bt=nt"}, {"format", "windows", "nt"}), "b22184ee5d71b91b");
    CB_CHECK_EQ(made(x86cc::Target::i86, {"-bt=dos", "-ml"}, {"format", "dos"}), "3fa6a892ae23600f");
    stdfs::remove_all(folder, ec);
});

CB_TEST("build.tool_folder.links_in_two_folders_on_two_threads_leave_the_working_folder_alone", [] {
    if (!own_tools::available() || !period_link::available()) return;
    std::error_code ec;
    const stdfs::path watcom = tools::in_toolchains("openwatcom/rel").value_or(testing::data_path("../toolchains/openwatcom/rel"));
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
    std::thread a([&] { for (int i = 0; i < 10; ++i) first = period_link::link(args, one, environment).exit_code; });
    std::thread b([&] { for (int i = 0; i < 10; ++i) second = period_link::link(args, two, environment).exit_code; });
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
