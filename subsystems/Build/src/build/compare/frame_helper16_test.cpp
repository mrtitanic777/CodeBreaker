// Functions whose frame a routine makes, as Windows 1's own programs have them (build/codegen16/helper_frame.hpp): made with nothing but what is ours and run
// in the emulator, beside the same functions with frames of their own.
#include <algorithm>
#include <initializer_list>
#include <string>
#include <string_view>
#include <vector>

#include "build/compare/program_run16.hpp"
#include "build/own_tools.hpp"
#include "core/bytes.hpp"
#include "core/fs.hpp"
#include "core/testing.hpp"
#include "core/text.hpp"

namespace {

namespace own_tools = cb::build::own_tools;
using Words = std::vector<std::string>;

auto compiled(const Words& words, const std::filesystem::path& folder) { return own_tools::run(own_tools::Tool::Compiler, cb::build::Processor::i86, words, folder, {}); }

void make(Words words, const std::filesystem::path& folder) {
    words.insert(words.begin(), "/nologo");
    const auto made = compiled(words, folder);
    if (made.exit_code != 0) CB_CHECK_EQ(cb::text::join(words, " ") + "\n" + made.out + made.err, "");
    CB_CHECK_EQ(made.exit_code, 0);
}

struct Ended {
    std::string out;
    int exit_code = 0;
};
Ended made_and_run(const Words& how, bool is_helped) {
    const std::filesystem::path data = cb::testing::data_path("build/testdata/frame_helper16");
    const cb::fs::ScopedTempDir folder("cb-frame16");
    const auto one = [&](const char* source, const char* object, std::initializer_list<const char*> more) {
        Words words = how;
        words.insert(words.end(), {"/c", "/AS", "/Gs", std::string("/Fo") + object});
        words.insert(words.end(), more.begin(), more.end());
        if (is_helped) words.emplace_back("/DHELPED");
        words.push_back(cb::fs::to_text(data / source));
        make(words, folder.path());
    };
    const auto framed = [&](const char* way, const char* name, const char* object, const char* helper) {
        // (the variables beside the array: 3 words at the most, and one that is not used in code that is not optimized)
        const std::string is_way = std::string("/DWAY=") + way, is_name = std::string("/DNAME=") + name, by = std::string("/NH") + helper;
        if (is_helped) one("framed.c", object, {is_way.c_str(), is_name.c_str(), "/DLARGE=251", by.c_str()});
        else one("framed.c", object, {is_way.c_str(), is_name.c_str(), "/DLARGE=251"});
    };
    framed("_near", "n_", "near.obj", "_near_frame");
    framed("_far", "f_", "far.obj", "_far_frame");
    one("main.c", "main.obj", {});
    Words linked = {"/AS", "/Feprogram.exe", "main.obj", "near.obj", "far.obj"};
    if (is_helped) {
        const auto made = own_tools::run(own_tools::Tool::Assembler, cb::build::Processor::i86, {"/nologo", "/c", "/Cp", "/Foframes.obj", cb::fs::to_text(data / "frames.asm")}, folder.path(), {});
        if (made.exit_code != 0) CB_CHECK_EQ(made.out + made.err, "");
        linked.emplace_back("frames.obj");
    }
    make(linked, folder.path());
    const auto run = cb::build::compare::run_program16(folder.path() / "program.exe", "", folder.path());
    CB_CHECK_EQ(run.failed, "");
    return {cb::text::replace_all(run.out, "\r\n", "\n"), run.exit_code};
}

CB_TEST("frame_helper16.functions_do_the_same_with_a_frame_a_routine_makes", [] {
    for (const Words& how : std::initializer_list<Words>{{"/Od"}, {"/Od", "/Zi"}, {"/Oxs"}, {"/Ox"}, {"/Oxs", "/G0"}, {"/Od", "/G0"}, {"/Oxs", "/G3"}, {"/Oxs", "/NF"}, {"/Oxs", "/Gw"}}) {
        const Ended own = made_and_run(how, false), helped = made_and_run(how, true);
        CB_CHECK(own.out.size() > 100);
        CB_CHECK_EQ(cb::text::join(how, " ") + "\n" + helped.out, cb::text::join(how, " ") + "\n" + own.out);
        CB_CHECK_EQ(own.exit_code, 0);
        CB_CHECK_EQ(helped.exit_code, 1);       // (the routines were there)
    }
});

bool says(std::string_view text, std::string_view what) { return text.find(what) != std::string_view::npos; }
bool has(const cb::Bytes& object, std::initializer_list<std::uint8_t> code) { return std::ranges::search(object, code).begin() != object.end(); }

CB_TEST("frame_helper16.the_call_stands_before_everything_and_a_near_return_ends_it", [] {
    const cb::fs::ScopedTempDir folder("cb-frame16");
    const auto object = [&](const char* text) {
        cb::fs::write_text(folder.path() / "a.c", text);
        make({"/c", "/AS", "/Oxs", "/Gs", "/Zl", "/NH_helper", "a.c"}, folder.path());
        const cb::Bytes bytes = cb::fs::read_file(folder.path() / "a.obj");
        CB_CHECK(says(std::string(bytes.begin(), bytes.end()), "_helper"));
        return bytes;
    };
    CB_CHECK(has(object("int f(void) { return 5; }"), {0xE8, 0, 0, 0, 0, 0xB8, 5, 0, 0xC3}));
    // a pascal function's arguments are the routine's to take off, and a far one's return is the routine's, too
    CB_CHECK(has(object("int _far _pascal f(int a, long b) { return a; }"), {0xE8, 0, 0, 0, 3, 0x8B, 0x46, 10, 0xC3}));
    // the first variable lies below BP, or below DS
    CB_CHECK(has(object("void g(int *); void f(void) { int a; g(&a); }"), {0xE8, 0, 0, 1, 0, 0x8D, 0x46, 0xFE}));
    CB_CHECK(has(object("void g(int *); void _far f(void) { int a; g(&a); }"), {0xE8, 0, 0, 1, 0, 0x8D, 0x46, 0xFC}));
});

CB_TEST("frame_helper16.what_the_routine_can_not_do_is_refused", [] {
    const cb::fs::ScopedTempDir folder("cb-frame16");
    const std::initializer_list<std::string_view> refused = {
        "void g(char *); void f(void) { char a[512]; g(a); }",
        "struct s { char a[512]; }; int _pascal f(struct s a) { return a.a[3]; }",
        "void _interrupt _far f(void) { }",
        "int _far _loadds f(int a) { return a; }",
        "int _far _saveregs f(int a) { return a; }",
        "int _fastcall f(int a) { return a; }",
        "void *_alloca(unsigned); void g(void *); void f(int a) { g(_alloca(a)); }",
    };
    for (const std::string_view text : refused)
        for (const char* how : {"/Od", "/Oxs"}) {
            cb::fs::write_text(folder.path() / "a.c", std::string(text) + "\n");
            CB_CHECK_EQ(std::string(text) + (compiled({"/nologo", "/c", "/AS", "/Gs", how, "a.c"}, folder.path()).exit_code == 0 ? "" : " (is no C)"), text);
            const auto made = compiled({"/nologo", "/c", "/AS", "/Gs", how, "/NH_helper", "a.c"}, folder.path());
            CB_CHECK_EQ(std::string(text) + (made.exit_code != 0 && says(made.out, "C1001") ? " refused" : " taken: " + made.out), std::string(text) + " refused");
        }
});

}  // namespace
