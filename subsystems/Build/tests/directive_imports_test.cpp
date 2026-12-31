// Programs for Windows that take functions out of an import library like Microsoft's, linked by directives and by LINK's arguments, and run.
#include <chrono>
#include <filesystem>
#include <string>
#include <system_error>
#include <vector>

#include "build/own_compiler.hpp"
#include "build/tools.hpp"
#include "core/fs.hpp"
#include "core/process.hpp"
#include "core/testing.hpp"
#include "core/testing_work.hpp"

namespace {

namespace stdfs = std::filesystem;
namespace tools = cb::build::tools;

// d.dll with a function that has a name, one that has a number only, a variable, and one that the library calls a constant; d.lib; k.lib
// for a function of Windows; and a.obj, which uses them all. (It ends with ExitProcess: after a return Windows may wait for the threads that load DLLs.)
stdfs::path folder() {
    const stdfs::path path = cb::testing::work_path("directive-imports-test");
    std::error_code error;
    stdfs::remove_all(path, error);
    stdfs::create_directories(path);
    cb::fs::write_text(path / "d.c", "int counter = 7;\nint fixed = 100;\nint twice(int a) { return a * 2; }\nint __stdcall more(int a) { return a + counter; }\n"
                                     "int __stdcall start(void *h, int why, void *r) { return 1; }\n");
    cb::fs::write_text(path / "d.def", "LIBRARY d\nEXPORTS\n twice\n more @5 NONAME\n counter DATA\n fixed CONSTANT\n");
    cb::fs::write_text(path / "a.c", "__declspec(dllimport) extern int counter;\nextern int *fixed;\nint twice(int);\n__declspec(dllimport) int __stdcall more(int);\n"
                                     "void __stdcall ExitProcess(unsigned);\n"
                                     "void start(void) { counter = 9; ExitProcess(twice(counter) + more(1) + *fixed); }\n");
    cb::fs::write_text(path / "k.c", "void __stdcall ExitProcess(unsigned code) {}\n");
    cb::fs::write_text(path / "k.def", "LIBRARY \"KERNEL32.dll\"\nEXPORTS\n ExitProcess\n");
    CB_CHECK_EQ(tools::compile_c(tools::Bits::ThirtyTwo, {"/nologo", "/LD", "/Zl", "d.c", "d.def", "/link", "/entry:start"}, path).exit_code, 0);
    CB_CHECK_EQ(tools::compile_c(tools::Bits::ThirtyTwo, {"/nologo", "/c", "/Zl", "/Gs", "a.c", "k.c"}, path).exit_code, 0);
    CB_CHECK_EQ(tools::library_c(tools::Bits::ThirtyTwo, {"/nologo", "/machine:ix86", "/out:k.lib", "/def:k.def", "k.obj"}, path).exit_code, 0);
    return path;
}

tools::Run by_directives(const stdfs::path& here, std::vector<std::string> more) {
    std::vector<std::string> all{"system", "nt", "option", "quiet,start=_start", "name", "a.exe", "file", "a.obj"};
    all.insert(all.end(), more.begin(), more.end());
    return tools::link(all, here);
}

}  // namespace

CB_TEST("build.directive_imports.the_program_runs", [] {
    const stdfs::path here = folder();
    constexpr unsigned kResult = 9 * 2 + 1 + 9 + 100;
    const auto result = [&](const char* program) {
        cb::process::ProcessSpec spec;
        spec.argv = {cb::fs::to_text(here / program)};
        spec.timeout = std::chrono::seconds(20);
        return cb::process::run(spec).exit_code;
    };
    const tools::Run linked = by_directives(here, {"library", "d.lib,k.lib"});
    CB_CHECK_EQ(linked.out + linked.err, "");
    CB_CHECK_EQ(linked.exit_code, 0);
    CB_CHECK_EQ(tools::link_c(tools::Bits::ThirtyTwo, {"/nologo", "/entry:start", "/subsystem:console", "a.obj", "d.lib", "k.lib", "/out:b.exe"}, here).exit_code, 0);
    if (!cb::sys::kWindows) return;
    CB_CHECK_EQ(result("a.exe"), kResult);
    CB_CHECK_EQ(result("b.exe"), kResult);
});

// The library's objects as they are would leave the program without a table that Windows finds.
CB_TEST("build.directive_imports.an_import_library_named_as_an_object_is_an_error", [] {
    const stdfs::path here = folder();
    const tools::Run run = by_directives(here, {"file", "d.lib"});
    CB_CHECK(run.exit_code != 0);
    CB_CHECK((run.out + run.err).find("pieces of an import table") != std::string::npos);
    CB_CHECK(!stdfs::exists(here / "a.exe"));
});

// The name of a variable without __declspec(dllimport) is not there, as with LINK: a jump in its place would be read as the variable.
CB_TEST("build.directive_imports.a_variable_has_only_the_place_with_its_address", [] {
    const stdfs::path here = folder();
    cb::fs::write_text(here / "v.c", "extern int counter;\n__declspec(dllimport) int __stdcall more(int);\nint start(void) { return counter + more(1); }\n");
    CB_CHECK_EQ(tools::compile_c(tools::Bits::ThirtyTwo, {"/nologo", "/c", "/Zl", "/Gs", "/Foa.obj", "v.c"}, here).exit_code, 0);
    const tools::Run run = by_directives(here, {"library", "d.lib,k.lib"});
    CB_CHECK(run.exit_code != 0);
    CB_CHECK((run.out + run.err).find("_counter") != std::string::npos);
});
