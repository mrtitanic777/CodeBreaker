// Programs and libraries of 32 bits made by one command, from the source to the linked file (build/own_compiler.hpp).
#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

#include "build/front/link_command.hpp"
#include "build/own_compiler.hpp"
#include "core/fs.hpp"
#include "core/testing.hpp"
#include "core/testing_work.hpp"

namespace {

namespace stdfs = std::filesystem;
using cb::build::tools::Bits;
using cb::build::tools::compile_c;

struct Folder {
    explicit Folder(std::string_view name) : path(cb::testing::work_path("front-link-test") / name) {
        std::error_code error;
        stdfs::remove_all(path, error);
        stdfs::create_directories(path);
    }
    std::string run(const std::vector<std::string>& arguments, int exit_code = 0) const {
        const auto run = compile_c(Bits::ThirtyTwo, arguments, path);
        CB_CHECK_EQ(run.exit_code, exit_code);
        return run.out;
    }
    void write(const char* name, std::string_view text) const { cb::fs::write_text(path / name, text); }
    std::string read(const char* name) const { return cb::fs::read_text(path / name); }
    bool has(const char* name) const { return stdfs::exists(path / name); }
    stdfs::path path;
};

std::uint32_t number(const std::string& bytes, std::size_t at, int size = 4) {
    std::uint32_t v = 0;
    for (int i = 0; i < size; ++i) v |= static_cast<std::uint32_t>(static_cast<unsigned char>(bytes.at(at + static_cast<std::size_t>(i)))) << (8 * i);
    return v;
}
// What a section of a program may do (0: there is no such section).
std::uint32_t kind_of_section(const std::string& program, std::string name) {
    name.resize(8);
    const std::size_t header = number(program, 0x3C);
    const std::size_t sections = header + 24 + number(program, header + 20, 2);
    for (std::size_t i = 0; i < number(program, header + 6, 2); ++i)
        if (program.compare(sections + 40 * i, 8, name) == 0) return number(program, sections + 40 * i + 36);
    return 0;
}

}  // namespace

CB_TEST("front_link.a_library_and_a_program_that_uses_it", [] {
    const Folder f("library");
    f.write("a.c", "__declspec(dllexport) int __stdcall twice(int a) { return a * 2; }\n__declspec(dllexport) int counter = 7;\n"
                   "int plain(int a) { return a + counter; }\nint __stdcall start(void *h, int why, void *r) { return 1; }\n");
    f.write("a.def", "LIBRARY a ; its name\nEXPORTS\n plain @5\n");
    CB_CHECK_EQ(f.run({"/LD", "/Zl", "a.c", "a.def", "/link", "/entry:start"}), std::string("a.c\n"));
    const std::string library = f.read("a.dll");
    for (const std::string name : {"_twice@4", "counter", "plain"}) CB_CHECK(library.find('\0' + name + '\0') != std::string::npos);
    CB_CHECK(f.has("a.lib") && !f.has("a.imp"));
    // (it is a DLL)
    CB_CHECK((number(library, number(library, 0x3C) + 22, 2) & 0x2000) != 0);

    f.write("b.c", "__declspec(dllimport) int __stdcall twice(int);\n__declspec(dllimport) extern int counter;\nint plain(int);\n"
                   "int start(void) { return twice(counter) + plain(1); }\n");
    CB_CHECK_EQ(f.run({"/Zl", "/O2", "/Feuse", "b.c", "a.lib", "/link", "/entry:start", "/subsystem:console"}), std::string("b.c\n"));
    const std::string program = f.read("use.exe");
    CB_CHECK(program.find("a.dll") != std::string::npos && program.find("_twice@4") != std::string::npos);
    CB_CHECK_EQ(number(program, number(program, 0x3C) + 92, 2), 3u);
});

CB_TEST("front_link.data_that_is_only_read_stays_apart", [] {
    const Folder f("rdata");
    f.write("a.c", "int _except_list;\nint _except_handler3(void) { return 1; }\nint v = 1;\nint start(void) { __try { v++; } __except (1) { return 2; } return v; }\n");
    CB_CHECK_EQ(f.run({"/Zl", "a.c", "/link", "/entry:start", "/subsystem:console"}), std::string("a.c\n"));
    const std::uint32_t kind = kind_of_section(f.read("a.exe"), ".rdata");
    CB_CHECK(kind != 0 && (kind & 0x80000000u) == 0);
});

// Reserved and used at once, of the stack and of the heap: LINK's own numbers, and those given.
CB_TEST("front_link.stack_and_heap", [] {
    const Folder f("stack");
    f.write("a.c", "int start(void) { return 0; }\n");
    const auto sizes = [&](std::vector<std::string> more) {
        std::vector<std::string> all = {"/Zl", "a.c"};
        all.insert(all.end(), more.begin(), more.end());
        all.insert(all.end(), {"/link", "/entry:start", "/subsystem:console"});
        if (more.empty()) all.push_back("/heap:0x30000,0x3000");
        CB_CHECK_EQ(f.run(all), std::string("a.c\n"));
        const std::string program = f.read("a.exe");
        const std::size_t at = number(program, 0x3C) + 0x60;
        return std::vector<std::uint32_t>{number(program, at), number(program, at + 4), number(program, at + 8), number(program, at + 12)};
    };
    CB_CHECK(sizes({"/F", "20000"}) == std::vector<std::uint32_t>{20000, 0x1000, 0x100000, 0x1000});
    CB_CHECK(sizes({}) == std::vector<std::uint32_t>{0x100000, 0x1000, 0x30000, 0x3000});
});

CB_TEST("front_link.what_is_missing_is_said", [] {
    const Folder f("missing");
    f.write("a.c", "int other(void);\nint start(void) { return other(); }\n");
    const std::string said = f.run({"/Zl", "a.c", "/link", "/entry:start", "/subsystem:console"}, 2);
    CB_CHECK(said.find("_other") != std::string::npos && said.find("Open Watcom") == std::string::npos);
    CB_CHECK(f.run({"/Zl", "a.c", "/link", "/nosuch"}, 2).find("'nosuch'") != std::string::npos);
    CB_CHECK_EQ(compile_c(Bits::Sixteen, {"/Zl", "a.c"}, f.path).exit_code, 2);
});
