// Tests of the compilers and the linker as the kernel holds them (build/tools.hpp).
#include "build/tools.hpp"

#include <atomic>
#include <string>
#include <thread>
#include <vector>

#include "core/fs.hpp"
#include "core/testing.hpp"

namespace cb::build {
namespace {

// A folder of its own, gone at the end.
struct Folder {
    explicit Folder(const std::string& name) : at(std::filesystem::temp_directory_path() / ("cb_build_tools_" + name)) {
        std::filesystem::remove_all(at);
        std::filesystem::create_directories(at);
    }
    ~Folder() {
        std::error_code ignored;
        std::filesystem::remove_all(at, ignored);
    }
    Folder(const Folder&) = delete;
    Folder& operator=(const Folder&) = delete;
    std::filesystem::path at;
};

// Many compiles of one source at once: each writes what the first, alone, wrote.
CB_TEST("build_tools.compiles_at_the_same_time_write_what_one_alone_writes", [] {
    if (!tools::available()) return;
    const Folder folder("same");
    const std::string source = "int table[4] = {1, 2, 3, 4};\n"
                               "int sum(int n) { int i, s = 0; for (i = 0; i < n; ++i) s += table[i & 3] * i; return s; }\n";
    fs::write_text(folder.at / "t.c", source);   // (one source: an object records its source's name and time)
    const auto object_of = [&](tools::Compiler compiler, const std::string& name) {
        const tools::Run run = tools::compile(compiler, {"-zq", "-s", "-fo=" + name + ".obj", "t.c"}, folder.at);
        return run.exit_code == 0 ? fs::read_file(folder.at / (name + ".obj")) : Bytes{};
    };
    const Bytes alone16 = object_of(tools::Compiler::I86, "alone16"), alone32 = object_of(tools::Compiler::I386, "alone32");
    CB_CHECK(!alone16.empty() && !alone32.empty() && alone16 != alone32);
    std::atomic<int> same{0};
    {
        std::vector<std::jthread> threads;
        for (int t = 0; t < 8; ++t)
            threads.emplace_back([&, t] {
                for (int i = 0; i < 10; ++i) {
                    const bool wide = (t + i) % 2 != 0;
                    same += object_of(wide ? tools::Compiler::I386 : tools::Compiler::I86, std::to_string(t)) == (wide ? alone32 : alone16);
                }
            });
    }
    CB_CHECK_EQ(same.load(), 80);
});

CB_TEST("build_tools.a_source_with_an_error_is_an_exit_code_and_a_message", [] {
    if (!tools::available()) return;
    const Folder folder("error");
    fs::write_text(folder.at / "bad.c", "int f(void) { return x; }\n");
    const tools::Run run = tools::compile(tools::Compiler::I386, {"-zq", "bad.c"}, folder.at);
    CB_CHECK_EQ(run.exit_code, 1);
    CB_CHECK(run.err.find("bad.c(1)") != std::string::npos);
    CB_CHECK(!tools::compilers_identity().empty());
});

// A DLL with no address to adjust: Windows 95 would not move IMM32, marked as one that can't be moved, and NetMeeting's Whiteboard did not start.
CB_TEST("build_tools.a_dll_without_fixups_can_still_be_moved", [] {
    if (!tools::available()) return;
    const Folder folder("movable");
    fs::write_text(folder.at / "m.c", "int __stdcall start(int a, int b, int c) { return a + b + c; }\n");
    CB_CHECK_EQ(tools::compile(tools::Compiler::I386, {"-zq", "-s", "-zl", "m.c"}, folder.at).exit_code, 0);
    for (const bool dll : {true, false}) {
        const std::string name = dll ? "m.dll" : "m.exe";
        fs::write_text(folder.at / "m.lnk", std::string("format windows nt") + (dll ? " dll" : "") + "\nname " + name + "\nfile m.obj\noption quiet, nodefaultlibs\noption start='_start@12'\n");
        const tools::Run linked = tools::link({"@m.lnk"}, folder.at);
        CB_CHECK_EQ(linked.exit_code == 0 ? std::string() : linked.out + linked.err, std::string());
        const Bytes image = fs::read_file(folder.at / name);
        const auto word = [&](std::size_t at) { return image.at(at) | image.at(at + 1) << 8 | image.at(at + 2) << 16 | image.at(at + 3) << 24; };
        const auto header = static_cast<std::size_t>(word(60));
        CB_CHECK_EQ(image.at(header + 22) & 1, dll ? 0 : 1);   // (relocations stripped)
        CB_CHECK_EQ(word(header + 164), dll ? 8 : 0);          // (the table's size: a block without entries)
    }
});

}  // namespace
}  // namespace cb::build
