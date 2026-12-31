// Tests of the compilers and the linker as the kernel holds them (build/tools.hpp).
#include "build/tools.hpp"

#include <atomic>
#include <string>
#include <thread>
#include <vector>

#include "build/link/omf_reader.hpp"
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

// Many marks for the emulator of the 8087: the record of the fixups fills up before that of the data, and once ended it between a mark and its bytes.
CB_TEST("build_tools.the_marks_of_floating_point_code_stand_with_their_bytes", [] {
    if (!tools::available()) return;
    const Folder folder("marks");
    for (int before = 0; before < 6; ++before) {
        std::string source = "double _far *p; double g;\nint n;\nvoid f(void) {\n";
        for (int i = 0; i < before; ++i) source += "  n = " + std::to_string(i) + ";\n";
        for (int i = 0; i < 80; ++i) source += i % 3 == 0 ? "  g = g + p[1];\n" : "  g = g * g;\n";
        fs::write_text(folder.at / "t.c", source + "}\n");
        const tools::Run run = tools::compile(tools::Compiler::I86, {"-bt=dos", "-zq", "-w0", "-zl", "-ecc", "-zmsc", "-mm", "-2", "-fpi", "-od", "-s", "-fo=t.obj", "t.c"}, folder.at, {{"CB_OWN_CODE_ALONE", "1"}});
        CB_CHECK_EQ(run.out + run.err, "");
        const linking::ObjectModule read = linking::read_omf(fs::read_file(folder.at / "t.obj"), "t.obj");        // (it refuses a fixup behind its bytes)
        CB_CHECK(!read.segments.empty());
    }
});

CB_TEST("build_tools.a_source_with_an_error_is_an_exit_code_and_a_message", [] {
    if (!tools::available()) return;
    const Folder folder("error");
    fs::write_text(folder.at / "bad.c", "int f(void) { return x; }\n");
    const tools::Run run = tools::compile(tools::Compiler::I386, {"-zq", "bad.c"}, folder.at);
    CB_CHECK_EQ(run.exit_code, 1);
    CB_CHECK(run.err.find("bad.c(1)") != std::string::npos);
    CB_CHECK(!tools::compilers_identity().empty());
    CB_CHECK_EQ(tools::own_compiler_identity().size(), 64u);
    CB_CHECK_EQ(tools::own_linker_identity().size(), 64u);
    CB_CHECK_EQ(tools::own_assembler_identity().size(), 64u);
    CB_CHECK(tools::own_linker_identity() != tools::own_compiler_identity());
});

}  // namespace
}  // namespace cb::build
