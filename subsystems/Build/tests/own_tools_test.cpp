#include "build/own_tools.hpp"

#include <filesystem>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "core/error.hpp"
#include "core/fs.hpp"
#include "core/process.hpp"
#include "core/sys.hpp"
#include "core/testing.hpp"
#include "core/testing_work.hpp"

using namespace cb;
namespace own_tools = cb::build::own_tools;
using Words = std::vector<std::string>;

namespace {

std::filesystem::path empty_folder(std::string_view name) {
    const std::filesystem::path path = testing::work_path("own-tools-test") / name;
    std::error_code error;
    std::filesystem::remove_all(path, error);
    std::filesystem::create_directories(path);
    return path;
}

}  // namespace

CB_TEST("own_tools.the_two_linkers_are_told_apart", [] {
    const std::filesystem::path dir = empty_folder("told-apart");
    fs::write_text(dir / "watcom.lnk", "# a program\nsys nt\nfile a.obj\n");
    fs::write_text(dir / "link.rsp", "/OUT:a.exe\na.obj\n");
    const auto is = [&](const Words& words) { return own_tools::are_directives(words, dir); };
    CB_CHECK(is({"system", "dos", "file", "a.obj"}));
    CB_CHECK(is({"FIL", "a.obj"}));
    CB_CHECK(is({"option quiet", "file a.obj"}));
    CB_CHECK(is({"@watcom.lnk"}));
    CB_CHECK(is({"@watcom"}));
    CB_CHECK(!is({"@link.rsp"}));
    CB_CHECK(!is({"/nologo", "a.obj"}));
    CB_CHECK(!is({"-out:a.exe", "a.obj"}));
    CB_CHECK(!is({"file.obj"}));
    CB_CHECK(!is({"main+file;"}));
    CB_CHECK(!is({}));
});

CB_TEST("own_tools.the_target_stands_first", [] {
    const own_tools::Call plain = own_tools::call_of(Words{"/c", "a.c"});
    CB_CHECK(!plain.has_target && plain.target == build::Processor::i386 && plain.arguments == (Words{"/c", "a.c"}));
    const own_tools::Call dos = own_tools::call_of(Words{"--target", "i86", "/c", "a.c"});
    CB_CHECK(dos.has_target && dos.target == build::Processor::i86 && dos.arguments == (Words{"/c", "a.c"}));
    CB_CHECK_THROWS_AS(UsageError, own_tools::call_of(Words{"--target", "z80"}));
    CB_CHECK_THROWS_AS(UsageError, own_tools::call_of(Words{"--target"}));
});

CB_TEST("own_tools.a_library_from_source_to_program", [] {
    if (!own_tools::available()) return;       // (the build tools are not in this system's kernel)
    const std::filesystem::path dir = empty_folder("library");
    fs::write_text(dir / "a.c", "int twice(int a) { return a * 2; }\n");
    fs::write_text(dir / "b.c", "int twice(int);\nint start(void) { return twice(21); }\n");
    const auto run = [&](own_tools::Tool tool, const Words& words) { return own_tools::run(tool, build::Processor::i386, words, dir, {}); };
    CB_CHECK_EQ(run(own_tools::Tool::Compiler, {"/c", "/Zl", "a.c", "b.c"}).exit_code, 0);
    CB_CHECK_EQ(run(own_tools::Tool::Librarian, {"/out:a.lib", "a.obj"}).exit_code, 0);
    CB_CHECK_EQ(run(own_tools::Tool::Linker, {"/entry:start", "/subsystem:console", "/out:b.exe", "b.obj", "a.lib"}).exit_code, 0);
    CB_CHECK(std::filesystem::exists(dir / "b.exe"));
    fs::write_text(dir / "d.def", "LIBRARY D\nEXPORTS\n twice\n");
    CB_CHECK_EQ(run(own_tools::Tool::ImportLibrarian, {"d.lib", "d.def"}).exit_code, 0);
    CB_CHECK(std::filesystem::exists(dir / "d.lib"));
    CB_CHECK_EQ(run(own_tools::Tool::Linker, {"none.obj"}).exit_code, 9);       // (as LINK 2.50's)
});

// Exceptions, __try and a division of 8 bytes call routines that Microsoft has in its library. Without it they are ours.
CB_TEST("own_tools.a_program_links_without_microsofts_library", [] {
    if (!own_tools::available()) return;
    const std::filesystem::path dir = empty_folder("without-library");
    fs::write_text(dir / "a.cpp", "extern \"C\" void __stdcall ExitProcess(unsigned);\n"
                                  "int gone;\nstruct T { int n; T(int i) : n(i) {} T(const T& t) : n(t.n) {} ~T() { ++gone; } };\n"
                                  "void thrower() { T a(1); throw T(30); }\n"
                                  "int caught() { try { T b(2); thrower(); } catch (T& t) { return t.n + gone; } return 0; }\n"
                                  "int fault() { __try { *(volatile int*)0 = 1; } __except (1) { return 5; } return 0; }\n"
                                  "__int64 divided(__int64 a, __int64 b) { return a / b; }\n"
                                  "extern \"C\" void start() { ExitProcess(caught() + fault() + (int)divided(300000000000, 100000000000)); }\n");
    // What of Windows is called: functions of these names and arguments, for the librarian to see how they are called.
    std::string functions = "#define F(name, parameters) unsigned long __stdcall name parameters { return 0; }\n", names = "LIBRARY KERNEL32\nEXPORTS\n";
    for (const auto& [name, count] : std::vector<std::pair<std::string, int>>{{"ExitProcess", 1}, {"GetProcessHeap", 0}, {"HeapAlloc", 3}, {"HeapFree", 3}, {"RaiseException", 4}, {"RtlUnwind", 4},
                                                                              {"SetUnhandledExceptionFilter", 1}, {"TlsAlloc", 0}, {"TlsGetValue", 1}, {"TlsSetValue", 2}}) {
        std::string parameters = count == 0 ? "void" : "int a";
        for (int i = 1; i < count; ++i) parameters += ", int " + std::string(1, static_cast<char>('a' + i));
        functions += "F(" + name + ", (" + parameters + "))\n";
        names += " " + name + "\n";
    }
    fs::write_text(dir / "system.c", functions);
    fs::write_text(dir / "system.def", names);
    const auto run = [&](own_tools::Tool tool, const Words& words) { return own_tools::run(tool, build::Processor::i386, words, dir, {}); };
    CB_CHECK_EQ(run(own_tools::Tool::Compiler, {"/nologo", "/c", "/Zl", "system.c"}).exit_code, 0);
    CB_CHECK_EQ(run(own_tools::Tool::Librarian, {"/nologo", "/machine:ix86", "/def:system.def", "/out:system.lib", "system.obj"}).exit_code, 0);
    CB_CHECK_EQ(run(own_tools::Tool::Compiler, {"/nologo", "/c", "/GX", "/Zl", "a.cpp"}).exit_code, 0);
    const Words line = {"/nologo", "/entry:start", "/subsystem:console", "/out:a.exe", "a.obj", "system.lib"};
    const build::ToolOutcome linked = run(own_tools::Tool::Linker, line);
    CB_CHECK_EQ(linked.out, "");
    CB_CHECK_EQ(linked.exit_code, 0);
    if (sys::kWindows && linked.exit_code == 0) {
        process::ProcessSpec spec;
        spec.argv = {fs::to_text(dir / "a.exe")};
        CB_CHECK_EQ(process::run(spec).exit_code, 40u);     // 30 and the two that were gone, 5, 3
    }
    // The whole way from the source; and a name that nobody has is still said.
    std::filesystem::remove(dir / "a.exe");
    CB_CHECK_EQ(run(own_tools::Tool::Compiler, {"/nologo", "/GX", "/Zl", "a.cpp", "system.lib", "/link", "/entry:start", "/subsystem:console"}).exit_code, 0);
    CB_CHECK(std::filesystem::exists(dir / "a.exe"));
    fs::write_text(dir / "b.cpp", "void nowhere(); extern \"C\" void start() { try { nowhere(); } catch (int) {} }\n");
    CB_CHECK_EQ(run(own_tools::Tool::Compiler, {"/nologo", "/c", "/GX", "/Zl", "b.cpp"}).exit_code, 0);
    const build::ToolOutcome missing = run(own_tools::Tool::Linker, {"/nologo", "/entry:start", "/subsystem:console", "b.obj", "system.lib"});
    CB_CHECK(missing.exit_code != 0);
    CB_CHECK(missing.out.find("nowhere") != std::string::npos && missing.out.find("CxxFrameHandler") == std::string::npos);
});
