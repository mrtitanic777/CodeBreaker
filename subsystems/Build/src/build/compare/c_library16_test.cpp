// Our own C library in 16 bits: programs for DOS and Windows, made with nothing but what is ours, and run in the emulator. What they have to write was
// recorded from the same objects linked with the library of Visual C++ 1.52c.
#include <format>
#include <initializer_list>
#include <set>
#include <string>
#include <vector>

#include "build/compare/program_run16.hpp"
#include "build/own_tools.hpp"
#include "core/bytes.hpp"
#include "core/fs.hpp"
#include "core/testing.hpp"
#include "core/text.hpp"

namespace {

namespace stdfs = std::filesystem;
namespace own_tools = cb::build::own_tools;

const stdfs::path& data() {
    static const stdfs::path folder = cb::testing::data_path("build/testdata/c_library");
    return folder;
}

using cb::build::compare::Coprocessor;

struct Ended {
    std::string out;
    int exit_code = 0;
};
void make(const std::string& name, const std::vector<std::string>& switches, const cb::fs::ScopedTempDir& folder) {
    std::vector<std::string> words = {"/nologo", "/Feprogram.exe"};
    words.insert(words.end(), switches.begin(), switches.end());
    words.push_back(cb::fs::to_text(data() / (name + ".c")));
    if (stdfs::exists(data() / (name + ".in"))) stdfs::copy_file(data() / (name + ".in"), folder.path() / (name + ".in"));
    const auto made = own_tools::run(own_tools::Tool::Compiler, cb::build::Processor::i86, words, folder.path(), {});
    if (made.exit_code != 0) CB_CHECK_EQ(made.out + made.err, "");
    CB_CHECK_EQ(made.exit_code, 0);
}
// `library`: a DLL that the program needs beside it.
Ended made_and_run(const std::string& name, const std::vector<std::string>& switches, Coprocessor coprocessor = Coprocessor::Present, const stdfs::path& library = {}, std::string_view keys = {}) {
    const cb::fs::ScopedTempDir folder("cb-clib16");
    make(name, switches, folder);
    if (!library.empty()) stdfs::copy_file(library, folder.path() / library.filename());
    const auto run = cb::build::compare::run_program16(folder.path() / "program.exe", "first \"second word\" third", folder.path(), cb::build::compare::kMostSteps16, coprocessor, keys);
    CB_CHECK_EQ(run.failed, "");
    return {cb::text::replace_all(run.out, "\r\n", "\n"), run.exit_code};
}
std::string expected(const std::string& name) { return cb::text::replace_all(cb::fs::read_text(data() / (name + ".expected")), "\r\n", "\n"); }

CB_TEST("c_library16.dos_programs_in_every_model", [] {
    for (const char* const model : {"/AS", "/AM", "/AC", "/AL"}) {
        const Ended run = made_and_run("versions_16", {model});
        CB_CHECK_EQ(run.out, expected("versions_16"));
        CB_CHECK_EQ(run.exit_code, 4);
    }
});

// What a program writes, line by line, but for the lines (from 1) where ours does otherwise on purpose: docs/development/own-compiler.md, "The C library".
void does_as_microsofts(const std::string& name, const std::vector<std::string>& switches, const std::set<std::size_t>& otherwise) {
    std::vector<std::string> all = switches;
    all.insert(all.end(), {"/F", "4000"});
    const std::string recorded = expected(name + "_16"), written = made_and_run(name, all).out;
    const auto theirs = cb::text::split(recorded, '\n'), ours = cb::text::split(written, '\n');
    CB_CHECK(ours.size() >= theirs.size());
    for (std::size_t i = 0; i < ours.size() && i < theirs.size(); ++i)
        if (!otherwise.contains(i + 1) && ours[i] != theirs[i]) CB_CHECK_EQ(std::format("{} {}: {}", name, i + 1, ours[i]), std::format("{} {}: {}", name, i + 1, theirs[i]));
}

CB_TEST("c_library16.programs_do_as_with_microsofts", [] {
    CB_CHECK_EQ(made_and_run("pointers_16", {}).out, expected("pointers_16"));
    for (const char* const name : {"strings", "scan", "country", "any_country", "program"}) does_as_microsofts(name, {}, {});
    does_as_microsofts("times", {}, {325});               // (then comes a time before 1970, which ends Microsoft's program)
    does_as_microsofts("math_errors", {}, {41});          // the tangent of what is nearly half of pi
    does_as_microsofts("numbers", {}, {19, 41, 99});      // atoi and all blanks, -0, rounding of the exact number
    does_as_microsofts("low_files", {}, {1, 343});        // ways to open and _setmode that do not exist are errors
    does_as_microsofts("more", {}, {23, 26, 36, 37, 38, 39, 42});   // 17 digits of a double; the letters _mktemp tries, and a seventh X
    does_as_microsofts("bessel", {}, {});                // (recorded from ours where Microsoft's is not right: compared with exact arithmetic)
    does_as_microsofts("streams", {"/AL"}, {46, 48, 52, 53});   // a buffer of 1, _fcloseall's number, stderr after it
});

// (1.52c has no numbers of 64 bits, and its scanf takes capital letters as the small ones)
CB_TEST("c_library16.whole_numbers", [] {
    for (const char* const model : {"/AS", "/AL"}) CB_CHECK_EQ(made_and_run("whole_16", {model}).out, expected("whole_16"));
});

CB_TEST("c_library16.far_texts_and_both_heaps", [] {
    for (const char* const model : {"/AS", "/AM", "/AC", "/AL"}) {
        const Ended run = made_and_run("far_16", {model});
        CB_CHECK_EQ(run.out, expected("far_16"));
        CB_CHECK_EQ(run.exit_code, 7);
    }
    for (const char* const model : {"/AS", "/AL"}) CB_CHECK_EQ(cb::text::replace_all(made_and_run("far_16", {"/GA", model}).out, "box far: ", ""), expected("far_16"));
});

// The heaps block by block, numbers in the old form, and a device that does not answer.
CB_TEST("c_library16.heaps_and_old_numbers", [] {
    for (const char* const model : {"/AS", "/AM", "/AC", "/AL"}) CB_CHECK_EQ(made_and_run("heaps_16", {model}).out, expected("heaps_16"));
    for (const char* const model : {"/AS", "/AL"})
        CB_CHECK_EQ(cb::text::replace_all(made_and_run("heaps_16", {"/GA", model}).out, "box heaps: ", ""), expected("heaps_16_windows"));
});

// _alloca, and localeconv with /J. (The last line is recorded from ours: Microsoft's takes only five words of waiting arguments along, and 65535 bytes for none.)
CB_TEST("c_library16.room_on_the_stack", [] {
    for (const char* const model : {"/AS", "/AM", "/AC", "/AL"})
        for (const char* const how : {"/Od", "/Ox"}) CB_CHECK_EQ(made_and_run("room_16", {model, how, "/J"}).out, expected("room_16"));
    for (const char* const model : {"/AS", "/AL"}) CB_CHECK_EQ(made_and_run("room_16", {"/GA", model}).out, "box room: 3714 1 1 0 1\n");
});

CB_TEST("c_library16.dos_and_the_bios", [] {
    for (const char* const model : {"/AS", "/AM", "/AC", "/AL"}) CB_CHECK_EQ(made_and_run("dos_16", {model}).out, expected("dos_16"));
});

// The program starts itself, in every way. (Where one program took another's place, Microsoft's gives it its name as the caller wrote it, ours as DOS does. In the
// large model Microsoft's cannot do that with a program of this size.)
CB_TEST("c_library16.programs_start_others", [] {
    for (const char* const model : {"/AS", "/AM", "/AC", "/AL"}) {
        const Ended run = made_and_run("starts", {model});
        CB_CHECK_EQ(cb::text::lower(run.out), cb::text::lower(expected("starts_16")));
        CB_CHECK_EQ(run.exit_code, 44);
    }
});

CB_TEST("c_library16.the_keyboard_and_the_screen", [] {
    for (const char* const model : {"/AS", "/AL"})
        CB_CHECK_EQ(made_and_run("keyboard", {model}, Coprocessor::Present, {}, "12 -7f\rword\r2.5,1234 abcz y=3a line\b\bnice\rtoolong\b\b\b\b\r$\r").out, expected("keyboard_16"));
});

CB_TEST("c_library16.a_long_double_has_80_bits", [] {
    for (const char* const model : {"/AS", "/AL"}) {
        CB_CHECK_EQ(made_and_run("long_double_16", {model, "/F", "4000"}).out, expected("long_double_16"));
        CB_CHECK_EQ(made_and_run("bessel_long_16", {model}).out, expected("bessel_long_16"));
    }
});

// With the words of Open Watcom's linker in place of LINK's.
Ended linked_with_directives(const std::string& name, const std::vector<std::string>& switches, const std::string& system) {
    const cb::fs::ScopedTempDir folder("cb-clib16");
    std::vector<std::string> words = {"/nologo", "/c", "/Foprogram.obj"};
    words.insert(words.end(), switches.begin(), switches.end());
    words.push_back(cb::fs::to_text(data() / (name + ".c")));
    CB_CHECK_EQ(own_tools::run(own_tools::Tool::Compiler, cb::build::Processor::i86, words, folder.path(), {}).exit_code, 0);
    const auto made = own_tools::link_directives({"system " + system + " option quiet file program.obj name program.exe"}, folder.path(), {{"LIB", ""}});
    CB_CHECK_EQ(made.out + made.err, "");
    if (made.exit_code != 0) return {};
    const auto run = cb::build::compare::run_program16(folder.path() / "program.exe", "first \"second word\" third", folder.path(), cb::build::compare::kMostSteps16, Coprocessor::Present);
    CB_CHECK_EQ(run.failed, "");
    return {cb::text::replace_all(run.out, "\r\n", "\n"), run.exit_code};
}

CB_TEST("c_library16.directives_find_the_library", [] {
    for (const char* const model : {"/AS", "/AM", "/AC", "/AL"}) CB_CHECK_EQ(linked_with_directives("versions_16", {model}, "dos").out, expected("versions_16"));
    CB_CHECK_EQ(linked_with_directives("window_16", {"/GA", "/AS"}, "windows").out, expected("window_16"));
});

CB_TEST("c_library16.programs_for_windows", [] {
    for (const char* const model : {"/AS", "/AL"}) {
        const Ended run = made_and_run("window_16", {"/GA", model});
        CB_CHECK_EQ(run.out, expected("window_16"));
        CB_CHECK_EQ(run.exit_code, 6);
    }
});

// What a program writes that calls the DLL `name`. The library works on the program's stack, which is not in its own data segment.
Ended with_library(const std::string& name, const std::vector<std::string>& switches, Coprocessor coprocessor = Coprocessor::Present, const stdfs::path& also = {}) {
    const cb::fs::ScopedTempDir folder("cb-clib16");
    const auto compile = [&](std::vector<std::string> words, const std::string& source, const std::string& definitions) {
        words.insert(words.end(), {"/nologo", cb::fs::to_text(data() / (source + ".c")), cb::fs::to_text(data() / (definitions + ".def"))});
        const auto made = own_tools::run(own_tools::Tool::Compiler, cb::build::Processor::i86, words, folder.path(), {});
        if (made.exit_code != 0) CB_CHECK_EQ(made.out + made.err, "");
        CB_CHECK_EQ(made.exit_code, 0);
    };
    std::vector<std::string> words = {"/GD", "/Felibrary.dll"};
    words.insert(words.end(), switches.begin(), switches.end());
    compile(words, name, "library_16");
    compile({"/GA", "/AS", "/Feprogram.exe"}, "uses_library_16", "uses_library_16");
    if (!also.empty()) stdfs::copy_file(also, folder.path() / also.filename());
    const auto run = cb::build::compare::run_program16(folder.path() / "program.exe", "", folder.path(), cb::build::compare::kMostSteps16, coprocessor);
    CB_CHECK_EQ(run.failed, "");
    return {cb::text::replace_all(run.out, "\r\n", "\n"), run.exit_code};
}

CB_TEST("c_library16.a_library_for_windows", [] {
    for (const char* const model : {"/ASw", "/AMw", "/ACw", "/ALw"}) {
        const Ended run = with_library("library_16", {model});
        CB_CHECK_EQ(run.out, expected("library_16"));
        CB_CHECK_EQ(run.exit_code, 3);
    }
});

CB_TEST("c_library16.a_library_with_no_start_or_an_end_of_its_own", [] {
    const std::string boxes = "box program: ccccccccc\nbox program: `````````\nbox program: twenty\nbox program: no more\n";
    for (const char* const model : {"/ASw", "/ALw"}) {
        CB_CHECK_EQ(with_library("small_library_16", {model}).out, boxes);
        CB_CHECK_EQ(with_library("small_library_16", {model, "/DOWN_END"}).out, boxes + "box library: its own end\n");
    }
});

CB_TEST("c_library16.a_full_stack_ends_the_program", [] {
    for (const char* const model : {"/AS", "/AL"}) {
        const Ended run = made_and_run("overflow_16", {model});
        CB_CHECK_EQ(run.out, "110 17\n\nrun-time error R6000\n- stack overflow\n");
        CB_CHECK_EQ(run.exit_code, 255);
        const cb::fs::ScopedTempDir folder("cb-clib16");
        make("overflow_16", {"/GA", model}, folder);
        CB_CHECK_EQ(cb::build::compare::run_program16(folder.path() / "program.exe", "", folder.path()).failed, "FatalAppExit: stack overflow");
    }
});

// The library's share of the 64 KB that all data of a small program has to fit in. With that of 1.52c this program takes 3292 bytes.
CB_TEST("c_library16.the_librarys_data_are_few", [] {
    const cb::fs::ScopedTempDir folder("cb-clib16");
    make("floating_16", {"/GA", "/AS"}, folder);
    const cb::Bytes program = cb::fs::read_file(folder.path() / "program.exe");
    const auto word = [&](std::size_t at) { return static_cast<std::size_t>(program.at(at) | program.at(at + 1) << 8); };
    const std::size_t header = word(0x3C), segments = header + word(header + 0x22), data = word(header + 0x0E);
    CB_CHECK_EQ(data, std::size_t{2});
    CB_CHECK(word(segments + (data - 1) * 8 + 6) < 3000);
});

CB_TEST("c_library16.without_floating_point_no_coprocessor_is_needed", [] {
    for (const char* const model : {"/AS", "/AL"}) {
        const Ended run = made_and_run("no_floating_16", {model}, Coprocessor::Absent);
        CB_CHECK_EQ(run.out, "ab 12 345678 ff\n");
        CB_CHECK_EQ(run.exit_code, 7);
    }
});

CB_TEST("c_library16.a_dos_program_computes_with_and_without_a_coprocessor", [] {
    for (const char* const model : {"/AS", "/AM", "/AC", "/AL"}) {
        for (const Coprocessor coprocessor : {Coprocessor::Present, Coprocessor::Absent}) {
            const Ended run = made_and_run("floating_16", {model}, coprocessor);
            CB_CHECK_EQ(run.out, expected("floating_16"));
            CB_CHECK_EQ(run.exit_code, 6);
        }
    }
});

// (Only without a coprocessor: the one of the program emulator rounds the functions to a double and does not note every error.)
CB_TEST("c_library16.the_emulator_gives_what_a_coprocessor_gives", [] {
    for (const char* const name : {"coprocessor", "coprocessor_16"}) {
        for (const char* const model : {"/AS", "/AL"}) {
            const Ended run = made_and_run(name, {model}, Coprocessor::Absent);
            CB_CHECK_EQ(run.out, expected(name));
            CB_CHECK_EQ(run.exit_code, 0);
        }
    }
});

CB_TEST("c_library16.a_windows_program_computes_with_a_coprocessor", [] {
    for (const char* const model : {"/AS", "/AM", "/AC", "/AL"}) CB_CHECK_EQ(cb::text::replace_all(made_and_run("floating_16", {"/GA", model}).out, "box floating: ", ""), expected("floating_16"));
});

// WIN87EM.DLL is a part of Windows 3.1, and not of ours. It takes the place of each floating instruction that the linker marked: one without a mark stops the run.
stdfs::path win87em() {
    const std::string name = "toolchains/microsoft/expanded/Win_3.1/WIN87EM.DLL";
    std::error_code error;
    stdfs::path library = cb::testing::data_path("../" + name);
    if (!stdfs::is_regular_file(library, error)) library = cb::testing::beside_checkout("CodeBreaker/" + name);
    if (!stdfs::is_regular_file(library, error)) throw cb::testing::Skipped("needs WIN87EM.DLL of Windows 3.1 (" + cb::fs::to_text(library) + ")");
    return library;
}

CB_TEST("c_library16.a_windows_program_computes_with_win87em", [] {
    const stdfs::path library = win87em();
    for (const char* const model : {"/ASw", "/ALw"}) CB_CHECK_EQ(with_library("library_16", {model}, Coprocessor::Absent, library).out, expected("library_16"));
    for (const char* const model : {"/AS", "/AM", "/AC", "/AL"}) {
        const Ended run = made_and_run("floating_16", {"/GA", model}, Coprocessor::Absent, library);
        CB_CHECK_EQ(cb::text::replace_all(run.out, "box floating: ", ""), expected("floating_16"));
        CB_CHECK_EQ(run.exit_code, 6);
    }
});

}  // namespace
