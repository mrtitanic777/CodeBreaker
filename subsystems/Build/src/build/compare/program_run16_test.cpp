// Whole 16-bit programs, made from their C by WinCompiler alone with the C library and the headers of Visual C++ 1.52c, and run in the emulator. What they
// have to write was taken from the same programs made by Microsoft's compiler and LINK 5.60, run the same way.
#include "build/compare/program_run16.hpp"

#include <initializer_list>
#include <string>
#include <system_error>
#include <vector>

#include "build/own_compiler.hpp"
#include "core/fs.hpp"
#include "core/testing.hpp"
#include "core/text.hpp"

namespace {

namespace stdfs = std::filesystem;
using cb::build::compare::ProgramRun16;
using cb::build::compare::run_program16;

// This checkout's toolchains, or those of the one beside it.
stdfs::path microsofts_compiler() {
    const std::string name = "toolchains/microsoft/compilers/msvc-1.52c";
    std::error_code error;
    if (stdfs::path own = cb::testing::data_path("../" + name); stdfs::is_directory(own, error)) return own;
    return cb::testing::beside_checkout("CodeBreaker/" + name);
}

class Workshop {
public:
    Workshop() : compiler_(microsofts_compiler()) {
        std::error_code error;
        if (!stdfs::is_regular_file(compiler_ / "lib" / "SLIBCE.LIB", error)) throw cb::testing::Skipped("needs Visual C++ 1.52c (" + cb::fs::to_text(compiler_) + ")");
        for (const auto& entry : stdfs::directory_iterator(cb::testing::data_path("build/testdata/linked16"))) stdfs::copy_file(entry.path(), folder_.path() / entry.path().filename());
    }
    void make(const std::vector<std::string>& arguments) const {
        const auto run = cb::build::tools::compile_c(cb::build::tools::Bits::Sixteen, arguments, folder_.path(), {{"INCLUDE", cb::fs::to_text(compiler_ / "include")}, {"LIB", cb::fs::to_text(compiler_ / "lib")}});
        if (run.exit_code != 0) CB_CHECK_EQ(run.out + run.err, "");
        CB_CHECK_EQ(run.exit_code, 0);
    }
    void runs(const char* program, const char* command_line, const std::string& out, int exit_code) const {
        const ProgramRun16 run = run_program16(folder_.path() / program, command_line, folder_.path());
        CB_CHECK_EQ(run.failed, "");
        CB_CHECK_EQ(cb::text::replace_all(run.out, "\r\n", "\n"), out);
        CB_CHECK_EQ(run.exit_code, exit_code);
    }

private:
    stdfs::path compiler_;
    cb::fs::ScopedTempDir folder_{"cb-linked16"};
};

const char* const kDos = "1 3 5 7 9 254 3 a\ntext joined 11\n1.414214 3.75\nread line 1\npath\n";

CB_TEST("program_run16.programs_for_dos_in_every_model", [] {
    const Workshop shop;
    for (const std::vector<std::string>& how : std::initializer_list<std::vector<std::string>>{{"/AS"}, {"/AM", "/Oxs"}, {"/AC", "/Ox"}, {"/AL", "/G3", "/Oxs"}, {"/AH"}, {"/AL", "/FPa"}, {"/AM", "/FPi87"}, {"/AS", "/F", "3000", "/Fm", "/Zi"}}) {
        std::vector<std::string> all = how;
        all.insert(all.end(), {"/nologo", "dos.c"});
        shop.make(all);
        shop.runs("dos.exe", "a b", kDos, 3);
    }
});

CB_TEST("program_run16.a_com_file", [] {
    const Workshop shop;
    shop.make({"/AT", "tiny.c"});
    shop.runs("tiny.com", "a b", "1 3 5 7 9 tiny joined 11 a\nread line 1\n", 5);
    for (const char* numbers : {"/FPi", "/FPi87", "/FPa"}) {
        shop.make({"/AT", numbers, "dos.c"});
        shop.runs("dos.com", "a b", kDos, 3);
    }
});

CB_TEST("program_run16.a_program_for_windows", [] {
    const Workshop shop;
    shop.make({"/GA", "/Zp1", "window.c", "window.def"});
    shop.runs("window.exe", "", "box Test: global text 12 345678\n", 0);
    shop.make({"/Gw", "/AM", "/Oxs", "window.c", "window.def", "libw.lib", "/link", "/NOD:MLIBCE", "mlibcew"});
    shop.runs("window.exe", "", "box Test: global text 12 345678\n", 0);
});

CB_TEST("program_run16.a_library_and_a_program_that_uses_it", [] {
    const Workshop shop;
    shop.make({"/GD", "/ALw", "library.c", "library.def"});
    for (const char* model : {"/AS", "/AL"}) {
        shop.make({"/GA", model, "/Oxs", "user.c", "user.def"});
        shop.runs("user.exe", "a line", "box us: 44 kept on 102 2.5 <a line>\n", 44);
    }
});

}  // namespace
