// Whole modules built by the program beside the tests with nothing of Open Watcom's: CB_OWN_FRONT=1 and an empty folder in the place of its own; and with
// Open Watcom's compilers where they are (CB_OWN_FRONT=0). The modules are made here, by our own compiler and linker.
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <iostream>
#include <string>
#include <vector>

#include "build/functions.hpp"
#include "build/own_tools.hpp"
#include "core/bytes.hpp"
#include "core/fs.hpp"
#include "core/process.hpp"
#include "core/testing.hpp"
#include "core/tools.hpp"
#include "formats/pe.hpp"
#include "jobs/workers.hpp"
#include "toolchain/watcom.hpp"
#include "usual_build.hpp"

namespace {

using namespace cb;
using namespace cb::build;
using Words = std::vector<std::string>;

struct WholeBuild {
    std::int64_t exit = 0;
    std::string said;
    std::filesystem::path image;
};

// `build MODULE --module` in a folder of its own. `c`: the folder with C that takes the place of the decompiler's (CB_C_FROM).
// `watcom`: Open Watcom's folder, for a build with its compilers.
WholeBuild whole_build(const std::filesystem::path& module, const std::filesystem::path& c = {}, const std::filesystem::path& watcom = {}) {
    const std::filesystem::path program = jobs::WorkerLauncher::for_this_program().exe().parent_path() / fs::program_file("CodeBreaker");
    if (!std::filesystem::exists(program)) throw testing::Skipped("needs CodeBreaker beside the tests");
    const std::filesystem::path dir = module.parent_path(), out = dir / "out", nothing = dir / "nothing";
    fs::make_dirs(nothing);
    process::ProcessSpec spec;
    spec.argv = {fs::to_text(program), "build", fs::to_text(module), "--module", "--out", fs::to_text(out)};
    spec.env = {{"CB_OWN_FRONT", "1"}, {"CB_OPENWATCOM", fs::to_text(nothing)}, {"CB_STATE", fs::to_text(dir / "state")}, {"CB_SERVICE", "off"}, {"CB_JOBS", "2"}, {"CB_C_FROM", fs::to_text(c)}};
    spec.env_remove = {"CB_WLINK", "CB_WCC", "CB_WASM"};
    if (!watcom.empty()) {
        spec.env["CB_OWN_FRONT"] = "0";
        spec.env["CB_OPENWATCOM"] = fs::to_text(watcom);
    }
    spec.err = process::Capture::Merge;
    spec.timeout = std::chrono::minutes(15);   // (a second or two; a computer with much to do takes minutes)
    const process::ProcessResult r = process::run(spec);
    return {static_cast<std::int64_t>(r.exit_code), std::string(as_text(r.out)), out / module.filename()};
}

bool says(const WholeBuild& b, std::string_view text) {
    const bool is = b.said.find(text) != std::string::npos;
    if (!is) std::cout << b.said;
    return is;
}

void run_own_tool(own_tools::Tool tool, Processor target, const Words& words, const std::filesystem::path& dir) {
    const ToolOutcome r = own_tools::run(tool, target, words, dir, {});
    CB_CHECK_EQ(r.out + std::to_string(r.exit_code), r.out + "0");
}

// A module's resources: those of the builds go through the script the build writes, a compiler of resources and the linker.
constexpr std::string_view kResources = "STRINGTABLE\nBEGIN\n 1, \"one\"\n 2, \"two\"\nEND\n"
                                        "7 RCDATA\nBEGIN\n 1, 2, 3\nEND\n"
                                        "1 VERSIONINFO\nFILEVERSION 1,2,3,4\nPRODUCTVERSION 1,2,3,4\nFILEOS 0x4L\nFILETYPE 0x2L\n"
                                        "BEGIN\n BLOCK \"StringFileInfo\"\n BEGIN\n  BLOCK \"040904E4\"\n  BEGIN\n   VALUE \"FileVersion\", \"1.2\\0\"\n  END\n END\nEND\n";

// Open Watcom's folder; without one the test is skipped.
std::filesystem::path open_watcom() {
    const auto folder = tools::in_toolchains("openwatcom/rel");
    if (!folder) throw testing::Skipped("needs Open Watcom in toolchains/openwatcom/rel");
    return *folder;
}

void built_with_its_resources_16(const std::filesystem::path& watcom) {
    if (!own_tools::available()) throw testing::Skipped("needs the build tools in the kernel");
    const fs::ScopedTempDir dir("ownbuild");
    fs::write_text(dir.path() / "tiny.c", "int counted = 3;\n"
                                          "int _far _pascal _export TWICE(int n) { return n * 2; }\n"
                                          "int _far _pascal _export COUNT(int by) { counted += by; return counted; }\n"
                                          "int _far _pascal ENTRY(void) { return 1; }\n");
    fs::write_text(dir.path() / "tiny.def", "LIBRARY TINY\nEXETYPE WINDOWS\nCODE PRELOAD MOVEABLE DISCARDABLE\nDATA PRELOAD MOVEABLE SINGLE\n"
                                            "EXPORTS\n TWICE @1\n COUNT @2\n");
    fs::write_text(dir.path() / "tiny.rc", kResources);
    run_own_tool(own_tools::Tool::Compiler, Processor::i86, {"/c", "/ASw", "/Gsw", "/G2", "/Os", "/Zl", "tiny.c"}, dir.path());
    run_own_tool(own_tools::Tool::Linker, Processor::i86, {"tiny.obj,tiny.dll,tiny.map,,tiny.def;"}, dir.path());
    run_own_tool(own_tools::Tool::ResourceCompiler, Processor::i86, {"-r", "-fo", "tiny.res", "tiny.rc"}, dir.path());
    run_own_tool(own_tools::Tool::ResourceCompiler, Processor::i86, {"tiny.res", "tiny.dll"}, dir.path());
    const WholeBuild all = whole_build(dir.path() / "tiny.dll", {}, watcom);
    CB_CHECK_EQ(all.exit, 0);
    CB_CHECK(says(all, "resources   3 of 3 the same in the image"));
    CB_CHECK(says(all, "exports     2 of 2 with the original's ordinal and name (0 of them point at stand-ins)"));
    CB_CHECK(says(all, "2 did what the original does"));
}

void built_with_its_resources_32(const std::filesystem::path& watcom) {
    if (!own_tools::available()) throw testing::Skipped("needs the build tools in the kernel");
    const fs::ScopedTempDir dir("ownbuild");
    fs::write_text(dir.path() / "flat.c", "int counted = 3;\nint twice(int n) { return n * 2; }\nint count(int by) { counted += by; return counted; }\n"
                                          "int __stdcall entry(void *module, unsigned reason, void *reserved) { return 1; }\n");
    fs::write_text(dir.path() / "flat.rc", kResources);
    run_own_tool(own_tools::Tool::Compiler, Processor::i386, {"/c", "/O1", "/Zl", "flat.c"}, dir.path());
    run_own_tool(own_tools::Tool::ResourceCompiler, Processor::i386, {"-r", "-fo", "flat.res", "flat.rc"}, dir.path());
    run_own_tool(own_tools::Tool::Linker, Processor::i386, {"/dll", "/entry:entry", "/export:twice", "/export:count", "/out:flat.dll", "flat.obj", "flat.res"}, dir.path());
    const WholeBuild all = whole_build(dir.path() / "flat.dll", {}, watcom);
    CB_CHECK_EQ(all.exit, 0);
    CB_CHECK(says(all, "resources   3 of 3 the same in the image"));
    CB_CHECK(says(all, "exports     2 of 2 with the original's ordinal and name (0 of them point at stand-ins)"));
    CB_CHECK(says(all, "2 did what the original does"));
}

// Moves the import address table of a module of our linker to the beginning of its code, over a function that nothing calls, as Microsoft's system
// libraries have it. The file is bound to addresses that read as `jmp` to bytes that are no instruction, and the bytes behind the table as a call of its first slot.
void move_import_table_into_the_code(const std::filesystem::path& file) {
    constexpr std::size_t kImports = 1, kImportAddressTable = 12, kDirectories = 96, kDescriptor = 20, kFirstThunk = 16;
    constexpr std::uint32_t kJump = 0xFFFF06EB, kNoInstruction = 0xFFFFFFFF;
    Bytes bytes = fs::read_file(file);
    const auto image = formats::pe::Image::parse(bytes);
    const auto read = [&](std::size_t at) { return static_cast<std::uint32_t>(bytes.at(at) | bytes.at(at + 1) << 8 | bytes.at(at + 2) << 16) | static_cast<std::uint32_t>(bytes.at(at + 3)) << 24; };
    const auto write = [&](std::size_t at, std::uint32_t value) {
        for (std::size_t i = 0; i < 4; ++i) bytes.at(at + i) = static_cast<std::uint8_t>(value >> (8 * i));
    };
    const auto place = [&](std::uint32_t rva) { return static_cast<std::size_t>(image.file_offset(rva).value()); };
    const auto base = static_cast<std::uint32_t>(image.header().image_base);
    const formats::pe::Section& code = image.sections().front();
    const auto first = static_cast<std::uint32_t>(code.virtual_address);
    std::uint32_t to = first;
    for (std::size_t descriptor = place(image.directory(kImports).rva); read(descriptor + kFirstThunk) != 0; descriptor += kDescriptor) {
        const std::uint32_t from = read(descriptor + kFirstThunk);
        write(descriptor + kFirstThunk, to);
        for (std::uint32_t slot = from; read(place(slot)) != 0; slot += 4, to += 4) {
            for (std::size_t at = place(first); at + 4 <= place(first) + code.virtual_size; ++at)
                if (read(at) == base + slot) write(at, base + to);
            write(place(to), to == first ? kJump : kNoInstruction);
        }
        write(place(to), 0);
        to += 4;
    }
    bytes.at(place(to)) = 0xE8;
    write(place(to) + 1, first - (to + 5));
    const std::size_t directory = image.header().e_lfanew + 24 + kDirectories + 8 * kImportAddressTable;
    write(directory, first);
    write(directory + 4, to - first);
    fs::write_file(file, bytes);
}

// OPENGL32: the slot of DCIBeginAccess was taken for a function, whose C stops where the addresses are no instructions, and the module was not built.
void built_without_a_slot_as_a_function(const std::filesystem::path& watcom) {
    if (!own_tools::available()) throw testing::Skipped("needs the build tools in the kernel");
    const fs::ScopedTempDir dir("ownbuild");
    const std::filesystem::path& at = dir.path();
    fs::write_text(at / "flat.c", "int __stdcall Beep(int a, int b);\nint __stdcall MessageBeep(int a);\nint counted = 3;\n"
                                  "int room(int a) { return a * a * a + a / 3 + a % 7; }\n"
                                  "int twice(int n) { return n * 2; }\n"
                                  "int beeps(int by) { counted += by; if (by == 77) return MessageBeep(by); return counted; }\n"
                                  "int ticks(int by) { if (by == 77) return Beep(by, 1); return by + 1; }\n"
                                  "int __stdcall entry(void *module, unsigned reason, void *reserved) { return 1; }\n");
    fs::write_text(at / "k.c", "int __stdcall Beep(int a, int b) { return 1; }\n");
    fs::write_text(at / "k.def", "LIBRARY KERNEL32.dll\nEXPORTS\n Beep\n");
    fs::write_text(at / "u.c", "int __stdcall MessageBeep(int a) { return 1; }\n");
    fs::write_text(at / "u.def", "LIBRARY USER32.dll\nEXPORTS\n MessageBeep\n");
    run_own_tool(own_tools::Tool::Compiler, Processor::i386, {"/c", "/O1", "/Zl", "flat.c", "k.c", "u.c"}, at);
    for (const std::string name : {"k", "u"}) run_own_tool(own_tools::Tool::Librarian, Processor::i386, {"/machine:ix86", "/out:" + name + ".lib", "/def:" + name + ".def", name + ".obj"}, at);
    run_own_tool(own_tools::Tool::Linker, Processor::i386,
                 {"/dll", "/opt:noref", "/entry:entry", "/export:twice", "/export:beeps", "/export:ticks", "/out:flat.dll", "flat.obj", "k.lib", "u.lib"}, at);
    move_import_table_into_the_code(at / "flat.dll");

    const WholeBuild all = whole_build(at / "flat.dll", {}, watcom);
    CB_CHECK_EQ(all.exit, 0);
    CB_CHECK(says(all, "1 left out, slots of the import address table and no functions: sub_001000"));
    CB_CHECK(says(all, "0 called but not reconstructed (stand-ins), 0 left unresolved"));
    CB_CHECK(says(all, "2 linked as the module's own instructions"));   // (the two jumps through the slots)
    CB_CHECK(says(all, "3 did what the original does"));
    CB_CHECK(says(all, "imports     2 (the original has 2); all are the original's"));

    // A caller whose C names the slot as a function has no such function to call: it alone is linked as its own instructions, which go through the slot.
    fs::make_dirs(at / "c");
    fs::write_text(at / "c" / "ticks.c", "int4 __cdecl ticks(int4 by) { if (by == 77) return sub_001000(); return by + 1; }\n");
    const WholeBuild named = whole_build(at / "flat.dll", at / "c", watcom);
    CB_CHECK_EQ(named.exit, 0);
    CB_CHECK(says(named, "1 left out, slots of the import address table and no functions: sub_001000"));
    CB_CHECK(says(named, "0 called but not reconstructed (stand-ins), 0 left unresolved"));
    CB_CHECK(says(named, "3 linked as the module's own instructions"));
    CB_CHECK(says(named, "0 because the compiler refused their C"));
    CB_CHECK(says(named, "3 did what the original does"));
    CB_CHECK(says(named, "imports     2 (the original has 2); all are the original's"));
}

}  // namespace

CB_TEST("own_build.a_32_bit_module_whose_import_slot_was_taken_for_a_function", [] { built_without_a_slot_as_a_function({}); });
CB_TEST("own_build.a_32_bit_module_whose_import_slot_was_taken_for_a_function_and_open_watcoms_compilers", [] { built_without_a_slot_as_a_function(open_watcom()); });

CB_TEST("own_build.a_windows_3_library_with_resources", [] { built_with_its_resources_16({}); });
CB_TEST("own_build.a_32_bit_module_with_resources", [] { built_with_its_resources_32({}); });
// (with CB_OWN_FRONT=0: Open Watcom's compilers and CodeBreaker's linker)
CB_TEST("own_build.a_windows_3_library_with_resources_and_open_watcoms_compilers", [] { built_with_its_resources_16(open_watcom()); });
CB_TEST("own_build.a_32_bit_module_with_resources_and_open_watcoms_compilers", [] { built_with_its_resources_32(open_watcom()); });

CB_TEST("own_build.a_windows_3_library_with_a_function_whose_c_is_refused", [] {
    if (!own_tools::available()) throw testing::Skipped("needs the build tools in the kernel");
    const fs::ScopedTempDir dir("ownbuild");
    fs::write_text(dir.path() / "tiny.c", "int counted = 3;\n"
                                          "int _far _pascal _export TWICE(int n) { return n * 2; }\n"
                                          "long _far _pascal _export PRODUCT(int a, int b) { return (long)a * b; }\n"
                                          "int _far _pascal _export COUNT(int by) { counted += by; return counted; }\n"
                                          "int _far _pascal _export LARGEST(int a, int b, int c) { int most = a; if (b > most) most = b; if (c > most) most = c; return most; }\n"
                                          "int _far _pascal _export WEP(int n) { return 1; }\n"
                                          "int _far _pascal ENTRY(void) { return 1; }\n");
    fs::write_text(dir.path() / "tiny.def", "LIBRARY TINY\nEXETYPE WINDOWS\nCODE PRELOAD MOVEABLE DISCARDABLE\nDATA PRELOAD MOVEABLE SINGLE\n"
                                            "EXPORTS\n WEP @1 RESIDENTNAME\n TWICE @2\n PRODUCT @3\n COUNT @4\n LARGEST @5\n");
    run_own_tool(own_tools::Tool::Compiler, Processor::i86, {"/c", "/ASw", "/Gsw", "/G2", "/Os", "/Zl", "tiny.c"}, dir.path());
    run_own_tool(own_tools::Tool::Linker, Processor::i86, {"tiny.obj,tiny.dll,tiny.map,,tiny.def;"}, dir.path());

    const WholeBuild all = whole_build(dir.path() / "tiny.dll");
    CB_CHECK_EQ(all.exit, 0);
    CB_CHECK(says(all, "from C      6 of 6 functions"));
    CB_CHECK(says(all, "exports     5 of 5 with the original's ordinal and name (0 of them point at stand-ins)"));
    CB_CHECK(std::filesystem::exists(all.image));

    // One function's C is refused: it has the original's instructions, the others stay as they were, and the report has the reason.
    fs::make_dirs(dir.path() / "c");
    fs::write_text(dir.path() / "c" / "LARGEST.c", "int _far _pascal LARGEST(int a, int b, int c) { return nothing_that_is_there; }\n");
    const WholeBuild one = whole_build(dir.path() / "tiny.dll", dir.path() / "c");
    CB_CHECK_EQ(one.exit, 0);
    CB_CHECK(says(one, "from C      5 of 6 functions; the original's instructions: 1 because the compiler refused their C"));
    CB_CHECK(says(one, "the compiler refused LARGEST: C"));
    CB_CHECK(says(one, "exports     5 of 5 with the original's ordinal and name (0 of them point at stand-ins)"));
    CB_CHECK(says(one, "5 did what the original does"));
});

CB_TEST("own_build.a_32_bit_module_with_a_refused_function_and_one_that_lacks_a_part", [] {
    if (!own_tools::available()) throw testing::Skipped("needs the build tools in the kernel");
    const fs::ScopedTempDir dir("ownbuild");
    fs::write_text(dir.path() / "flat.c", "int counted = 3;\nint twice(int n) { return n * 2; }\nint count(int by) { counted += by; return counted; }\n"
                                          "int __stdcall entry(void *module, unsigned reason, void *reserved) { return 1; }\n");
    run_own_tool(own_tools::Tool::Compiler, Processor::i386, {"/c", "/O1", "/Zl", "flat.c"}, dir.path());
    run_own_tool(own_tools::Tool::Linker, Processor::i386, {"/dll", "/entry:entry", "/export:twice", "/export:count", "/out:flat.dll", "flat.obj"}, dir.path());
    run_own_tool(own_tools::Tool::Linker, Processor::i386, {"/fixed", "/subsystem:console", "/entry:count", "/out:fixed.exe", "flat.obj"}, dir.path());
    fs::make_dirs(dir.path() / "c");
    fs::write_text(dir.path() / "c" / "count.c", "int count(int by) { return nothing_that_is_there; }\n");

    const WholeBuild one = whole_build(dir.path() / "flat.dll", dir.path() / "c");
    CB_CHECK_EQ(one.exit, 0);
    CB_CHECK(says(one, "from C      2 of 3 functions; the original's instructions: 1 because the compiler refused their C"));
    CB_CHECK(says(one, "the compiler refused count: C"));
    CB_CHECK(says(one, "2 did what the original does"));

    // Without a relocation table its data cannot be carried: an error and no program, not a program that lacks something.
    const WholeBuild none = whole_build(dir.path() / "fixed.exe");
    CB_CHECK_EQ(none.exit, 1);
    CB_CHECK(says(none, "fixed.exe: NOT BUILT: its data is missing: the module has no relocation table"));
    CB_CHECK(!std::filesystem::exists(none.image));
});

// The functions of a 32-bit module as they are linked to be judged: `option undefsok` lets a link go through without the C library, and then what calls it
// does something else than the original.
CB_TEST("own_build.a_32_bit_function_that_is_judged_has_the_c_library", [] {
    testing::needs_open_watcoms_tools();
    const toolchain::watcom::OpenWatcom ow(open_watcom());
    if (!own_tools::available()) throw testing::Skipped("needs the build tools in the kernel");
    constexpr auto k32 = toolchain::watcom::Target::Win32;
    functions::Tools32 tools;
    tools.wcc = {ow.cc(k32), ow.environment(k32)};
    tools.wlink = ow.tool("wlink");
    tools.wasm = ow.tool("wasm");
    tools.link_head = ow.library_folder_lines(k32);
    tools.link_head.push_back("option map");
    tools.runtime_lines = {"library clib3r.lib"};
    tools.publics = [](ByteView) { return Words{"_measured"}; };
    const fs::ScopedTempDir dir("ownbuild");
    const functions::Texts texts = {{"measured", "int __cdecl measured(const char *a, double *x) { *x = sin(*x); return (int)strlen(a) + strcmp(a, \"other\"); }"}};
    functions::FunctionBuilder builder({});
    const functions::Built32 built = builder.build32(tools, {.header = "#include <math.h>\n#include <string.h>\n", .texts = texts, .order = {"measured"}, .outdir = dir.path(), .cflags = {"-zq", "-bt=nt", "-5r"}, .jobs = 1});
    for (const auto& [name, why] : built.dropped) std::cerr << "  " << name << ": " << why << '\n';
    CB_CHECK(built.dll.has_value());
    const std::string map = fs::read_text(dir.path() / "m.map");
    CB_CHECK(map.find("clib3r.lib") != std::string::npos);
    CB_CHECK(map.find("Unresolved References") == std::string::npos);
});

// What is about Open Watcom's tools (usual_build.hpp), in processes that use them.
CB_TEST("own_build.the_builds_with_open_watcoms_tools_stay_as_they_were", [] {
    if (!cb::toolchain::watcom::is_replaced()) return;
    for (const char* test : {"build.driver.tool_prefers_binnt",
                             "build.flat_thunk.a_build_without_its_tools_or_sources_fails_with_a_reason",
                             "build.flat_thunk.the_command_classifies_recovers_and_diffs",
                             "build.functions.build16_links_and_says_where_each_function_is",
                             "build.functions.build32_exports_what_it_built_and_jumps_to_the_original_for_what_it_lacks",
                             "build.functions.options_a_text_asks_for",
                             "build.module.build_without_openwatcom_is_a_usage_error_and_a_foreign_kind_is_refused",
                             "build.resources.string_tables_beyond_ascii_are_payloads_in_a_utf8_source",
                             "build.resources.without_a_resource_compiler_the_compile_is_a_tool_error",
                             "source.vxd.owbuild.the_command_says_what_happened_to_the_first_driver",
                             "source.vxd.owbuild.the_tools_of_an_openwatcom_tree",
                             "source.vxd.owbuild.without_the_tools_a_build_says_so",
                             "toolchain.watcom.an_openwatcom_for_linux_serves_there",
                             "toolchain.watcom.the_32_bit_tools_serve_where_the_64_bit_ones_are_missing_or_cannot_run",
                             "toolchain.watcom.tools_and_environment"}) {
        process::ProcessSpec spec;
        spec.argv = {fs::to_text(jobs::WorkerLauncher::for_this_program().exe()), "--filter", test};
        spec.env = {{"CB_OWN_FRONT", "0"}};
        spec.err = process::Capture::Merge;
        spec.timeout = std::chrono::minutes(3);
        const process::ProcessResult r = process::run(spec);
        CB_CHECK(says({static_cast<std::int64_t>(r.exit_code), std::string(as_text(r.out)), {}}, "1 passed, 0 failed"));
    }
});
