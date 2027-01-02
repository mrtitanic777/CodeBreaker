// Tests of a native C++ program's way back to C++ (decompile/cpp_l2 -> the C++17 back end's "cpp" rules, docs/guides/cpp-output.md) on
// programs with known source: decompile/testdata/native_cpp (zoo.cpp, errors.cpp; each built by Visual C++ for x64 and x86, /O2 and /Od).
//
// The proof for a program: the C++ the decompiler writes is compiled with Visual C++ and run, and prints what the original does. Measured
// for each: the classes and methods it comes back with (members of a class, against functions left free), whether it compiles, whether it
// behaves the same; the table is printed (one line per program) so a change shows what it moved.
//
// It needs the decompiler program and Visual C++ (vcvarsall.bat); a machine without either skips.
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <regex>
#include <sstream>

#include "core/env.hpp"
#include "base/tree_config.hpp"
#include "core/fs.hpp"
#include "core/tools.hpp"
#include "core/testing.hpp"
#include "core/text.hpp"
#include "engine/lane_kit.hpp"

using namespace cb;
using namespace cb::engine;
namespace stdfs = std::filesystem;

namespace {

// Visual Studio's vcvarsall.bat (beside the vcvars64.bat the locator finds): empty where there is no Visual Studio.
stdfs::path vcvarsall() {
    const auto vcvars64 = tools::vcvars64();
    return vcvars64 ? vcvars64->parent_path() / "vcvarsall.bat" : stdfs::path();
}

struct Measured {
    std::size_t classes = 0, members = 0, tries = 0, catches = 0;
    std::size_t library = 0;   // uses of the C++ library's string and vector in the text
    bool compiled = false, same = false;
};

std::string run_text(const stdfs::path& exe) {
    const stdfs::path out = exe.parent_path() / "out.txt";
    std::system(("\"\"" + fs::to_text(exe) + "\" > \"" + fs::to_text(out) + "\" 2>&1\"").c_str());
    return fs::read_text(out);
}

// The program as C++ (as the decompiler writes it), compiled for `arch`, run.
Measured measure(LaneKit& kit, const std::string& build, const std::string& arch, std::string* text = nullptr) {
    Measured m;
    fs::ScopedTempDir dir("cb-native-cpp");
    const stdfs::path exe = dir.path() / (build + ".exe");
    stdfs::copy_file(testing::data_path("decompile/testdata/native_cpp/" + build + ".exe"), exe);
    const decompile::decompiler::AsC c = kit.decompiler().as_c(exe);
    if (text != nullptr) *text = c.text;
    const stdfs::path cpp = dir.path() / (build + ".cpp");
    fs::write_text(cpp, c.text);
    std::string companion;   // (the functions the C++ could not take, written as C: built beside it)
    for (const auto& [name, body] : c.files)
        if (name.ends_with("_c.c")) {
            fs::write_text(dir.path() / name, body);
            companion = " \"" + fs::to_text(dir.path() / name) + "\"";
        }
    const std::regex cls(R"((?:^|\n)(?:namespace \w+ \{ )?class \w+(?: : public [^{\n]+)? \{)");
    m.classes = static_cast<std::size_t>(std::distance(std::sregex_iterator(c.text.begin(), c.text.end(), cls), std::sregex_iterator()));
    const std::regex member(R"(
(?:[A-Za-z_][\w:<>*&, ]* \**)?\w+::~?\w+\([^
]*\)(?: :[^{
]*)? \{)");   // a definition `Class::name(...) {`
    m.members = static_cast<std::size_t>(std::distance(std::sregex_iterator(c.text.begin(), c.text.end(), member), std::sregex_iterator()));
    for (std::size_t at = c.text.find("try {"); at != std::string::npos; at = c.text.find("try {", at + 1)) ++m.tries;
    for (std::size_t at = c.text.find("} catch ("); at != std::string::npos; at = c.text.find("} catch (", at + 1)) ++m.catches;
    for (std::size_t at = c.text.find("std::string"); at != std::string::npos; at = c.text.find("std::string", at + 1)) ++m.library;
    const stdfs::path re = dir.path() / "re.exe";
    const std::string command = std::string("cmd /c \"\"") + fs::to_text(vcvarsall()) + "\" " + arch + " >nul 2>&1 && cl /nologo /std:c++17 /EHsc /MD /w /Fe:\"" + fs::to_text(re) +
                                "\" /Fo:\"" + fs::to_text(dir.path()) + "\\\\\" \"" + fs::to_text(cpp) + "\"" + companion + " user32.lib > \"" + fs::to_text(dir.path() / "cl.log") + "\" 2>&1\"";
    std::system(command.c_str());
    m.compiled = stdfs::exists(re);
    std::string printed, expected;
    if (m.compiled) {
        printed = run_text(re);
        expected = run_text(exe);
        m.same = printed == expected;
    }
    if (!m.same)   // (the folder goes with the test: CB_NATIVE_CPP_KEEP=<dir> keeps its C++)
        if (const auto keep = env::get("CB_NATIVE_CPP_KEEP")) {
            stdfs::create_directories(fs::from_text(*keep));
            stdfs::copy_file(cpp, fs::from_text(*keep) / cpp.filename(), stdfs::copy_options::overwrite_existing);
        }
    if (!m.compiled) {   // (what the compiler said, its first errors)
        std::size_t shown = 0;
        const std::string log = fs::read_text(dir.path() / "cl.log");
        for (const std::string_view line : text::lines(log))
            if (line.find(" error ") != std::string_view::npos && shown++ < 8) std::cout << "  " << line << "\n";
    }
    if (m.compiled && !m.same) {   // (the first line that differs)
        const auto mine = text::lines(printed), theirs = text::lines(expected);
        std::size_t k = 0;
        while (k < mine.size() && k < theirs.size() && mine[k] == theirs[k]) ++k;
        std::cout << std::format("  line {}: the original prints '{}', the C++ '{}'\n", k + 1, k < theirs.size() ? std::string(theirs[k]) : "nothing",
                                 k < mine.size() ? std::string(mine[k]) : "nothing");
    }
    std::cout << std::format("native_cpp {}: {} classes, {} members, compiles {}, behaves the same {}\n", build, m.classes, m.members, m.compiled ? "yes" : "no",
                             m.same ? "yes" : "no");
    return m;
}

bool ready(std::optional<config::Config>& config) {
    cb::testing::require(vcvarsall(), "Visual C++");
    config = cb::testing::config_of_this_tree();
    return true;
}

}  // namespace

CB_TEST("engine.native_cpp.an_x64_program_comes_back_as_classes_that_compile_and_behave_the_same", [] {
    CB_WINDOWS_ONLY("it runs Visual C++ and the programs");
    std::optional<config::Config> config;
    if (!ready(config)) return;
    fs::ScopedTempDir state("cb-native-cpp-state");
    const fs::ScopedEnv scoped("CB_STATE", fs::to_text(state.path()));
    LaneKit kit(*config);
    for (const char* build : {"zoo_x64_Od", "zoo_x64_O2"}) {
        const Measured m = measure(kit, build, "x64");
        CB_CHECK(m.classes >= 5);    // Animal, Dog, Bird, Swimmer, Duck
        CB_CHECK(m.members >= 16);   // their constructors, destructors and virtual functions, written as members
        CB_CHECK(m.compiled);
        CB_CHECK(m.same);
    }
});

CB_TEST("engine.native_cpp.an_x86_program_comes_back_as_classes_that_compile_and_behave_the_same", [] {
    CB_WINDOWS_ONLY("it runs Visual C++ and the programs");
    std::optional<config::Config> config;
    if (!ready(config)) return;
    fs::ScopedTempDir state("cb-native-cpp-state");
    const fs::ScopedEnv scoped("CB_STATE", fs::to_text(state.path()));
    LaneKit kit(*config);
    {
        const Measured m = measure(kit, "zoo_x86_Od", "x86");
        CB_CHECK(m.classes >= 5);
        CB_CHECK(m.members >= 16);
        CB_CHECK(m.compiled);
        CB_CHECK(m.same);
    }
    {   // (optimised: the constructors are inlined into the function that allocates the objects: each comes out as the constructor it was)
        const Measured m = measure(kit, "zoo_x86_O2", "x86");
        CB_CHECK(m.classes >= 5);
        CB_CHECK(m.members >= 16);
        CB_CHECK(m.compiled);
        CB_CHECK(m.same);
    }
});

// try and catch: the tables of exception handling (the states of the code, the handlers' funclets, the frame the funclets share with their
// function) become `try { } catch (T& e) { }`, and `_CxxThrowException` a `throw`.
CB_TEST("engine.native_cpp.exceptions_come_back_as_try_and_catch_that_behave_the_same", [] {
    CB_WINDOWS_ONLY("it runs Visual C++ and the programs");
    std::optional<config::Config> config;
    if (!ready(config)) return;
    fs::ScopedTempDir state("cb-native-cpp-state");
    const fs::ScopedEnv scoped("CB_STATE", fs::to_text(state.path()));
    LaneKit kit(*config);
    for (const char* build : {"catches_x64_Od", "catches_x64_O2", "catches_x86_Od", "catches_x86_O2"}) {
        const Measured m = measure(kit, build, std::string(build).find("x86") != std::string::npos ? "x86" : "x64");
        CB_CHECK(m.classes >= 2);
        CB_CHECK(m.members >= 6);
        CB_CHECK(m.tries >= 1);
        CB_CHECK(m.catches >= 3);   // Warning, Fault and int
        CB_CHECK(m.compiled);
        CB_CHECK(m.same);
    }
});

// A program of Visual C++ 4.0: its constructors and destructors register the exception record themselves and keep the state in the frame. Nothing of
// that is the source's: a constructor comes back with its base in the initialiser list, a destructor that only runs its base's as an empty one, and
// what is thrown and caught is a pointer to an object, as the class library of the time did it.
CB_TEST("engine.native_cpp.constructors_with_exception_frames_of_the_1990s_come_back_as_the_source_had_them", [] {
    CB_WINDOWS_ONLY("it runs Visual C++ and the programs");
    std::optional<config::Config> config;
    if (!ready(config)) return;
    fs::ScopedTempDir state("cb-native-cpp-state");
    const fs::ScopedEnv scoped("CB_STATE", fs::to_text(state.path()));
    LaneKit kit(*config);
    std::string text;
    const Measured m = measure(kit, "frames_vc4_O2", "x86", &text);
    CB_CHECK(m.classes >= 4);    // Shape, Square, Tile, Trouble
    CB_CHECK(m.members >= 11);
    CB_CHECK_EQ(m.catches, std::size_t{1});
    CB_CHECK(text.find("Square::Square(std::int32_t a1) : ::Shape() {") != std::string::npos);
    CB_CHECK(text.find("Tile::Tile(std::int32_t a1, std::int32_t a2) : ::Square(a1) {") != std::string::npos);
    CB_CHECK(text.find("catch (::Trouble *") != std::string::npos);
    CB_CHECK(m.compiled);
    CB_CHECK(m.same);
});

// Objects a function keeps in its frame, of the same compiler: one with a destructor and one whose destructor the compiler made, on every way out, in a
// loop with the constructor copied in, and left by an exception. Each is one declaration again, and the compiler's destructor is written nowhere.
CB_TEST("engine.native_cpp.objects_of_a_function_come_back_as_declarations", [] {
    CB_WINDOWS_ONLY("it runs Visual C++ and the programs");
    std::optional<config::Config> config;
    if (!ready(config)) return;
    fs::ScopedTempDir state("cb-native-cpp-state");
    const fs::ScopedEnv scoped("CB_STATE", fs::to_text(state.path()));
    LaneKit kit(*config);
    std::string text;
    const Measured m = measure(kit, "locals_vc4_O2", "x86", &text);
    std::size_t declared = 0;
    for (std::size_t at = text.find(" object_"); at != std::string::npos; at = text.find(" object_", at + 1)) ++declared;
    CB_CHECK_EQ(declared, std::size_t{3});   // ask's, two_ways's, inside's
    CB_CHECK(text.find("Dialog::~Dialog") == std::string::npos);
    CB_CHECK(m.compiled);
    CB_CHECK(m.same);
});

// Objects of a class without virtual functions, as MFC's CString is (texts.cpp, Visual C++ 4.0): its destructor is the one the unwinding tables name, its
// constructors -- three take one argument -- are what is called first on the objects in frames, and each object is one declaration again.
CB_TEST("engine.native_cpp.objects_of_a_class_without_a_table_come_back_as_declarations", [] {
    CB_WINDOWS_ONLY("it runs Visual C++ and the programs");
    std::optional<config::Config> config;
    if (!ready(config)) return;
    fs::ScopedTempDir state("cb-native-cpp-state");
    const fs::ScopedEnv scoped("CB_STATE", fs::to_text(state.path()));
    LaneKit kit(config::Config::load(config->checkout_root()));
    std::string text;
    const Measured m = measure(kit, "texts_vc4_O2", "x86", &text);
    std::size_t declared = 0;
    for (std::size_t at = text.find(" object_"); at != std::string::npos; at = text.find(" object_", at + 1)) ++declared;
    CB_CHECK(declared >= std::size_t{4});   // empty_one's, named's, copied's, numbered's
    CB_CHECK(text.find("::~Class_") != std::string::npos);
    CB_CHECK(m.compiled);
    CB_CHECK(m.same);
});

// The methods no table holds (methods.cpp, built by Visual C++ 4.0): Door's are methods of the class whose functions call them, the one that calls the function
// of Windows' with its own name among them; Counter, which has no virtual function, is a class known by its methods. One that gives nothing back is void.
CB_TEST("engine.native_cpp.methods_no_table_holds_are_methods", [] {
    CB_WINDOWS_ONLY("it runs Visual C++ and the programs");
    std::optional<config::Config> config;
    if (!ready(config)) return;
    fs::ScopedTempDir state("cb-native-cpp-state");
    const fs::ScopedEnv scoped("CB_STATE", fs::to_text(state.path()));
    LaneKit kit(*config);
    std::string text;
    const Measured m = measure(kit, "methods_vc4_O2", "x86", &text);
    const auto times = [&](const std::string& what) {
        std::size_t n = 0;
        for (std::size_t at = text.find(what); at != std::string::npos; at = text.find(what, at + 1)) ++n;
        return n;
    };
    CB_CHECK(times("std::int32_t Class_") >= std::size_t{3});   // Counter's start, add and total
    CB_CHECK_EQ(times("std::int32_t Door::sub_"), std::size_t{2});   // room and Sleep
    CB_CHECK(times("cbx::Sleep(") >= std::size_t{1});   // (what the last call left is given back by the return itself, in no variable)
    CB_CHECK_EQ(times("iVar1 = cb_cast<std::int32_t>(cbx::Sleep("), std::size_t{0});
    CB_CHECK(m.compiled);
    CB_CHECK(m.same);
});

// Arguments pushed before a call through a table that are for a later call, and the constructors of derived classes, inlined: `add(s->weigh(r, 2), l->state(), 9)` pushes the 9 first, and `state` is no function of one.
CB_TEST("engine.native_cpp.what_is_pushed_for_a_later_call_is_that_calls", [] {
    CB_WINDOWS_ONLY("it runs Visual C++ and the programs");
    std::optional<config::Config> config;
    if (!ready(config)) return;
    fs::ScopedTempDir state("cb-native-cpp-state");
    const fs::ScopedEnv scoped("CB_STATE", fs::to_text(state.path()));
    LaneKit kit(config::Config::load(config->checkout_root()));
    std::string text;
    const Measured m = measure(kit, "slots_vc4_O2", "x86", &text);
    CB_CHECK(text.find("pushed_") == std::string::npos);
    CB_CHECK(text.find("unaff_") == std::string::npos);
    CB_CHECK(m.compiled);
    CB_CHECK(m.same);
});

// Destructors the compiler made, in a program built without optimisation (holders.cpp, Visual C++ 4.0 /Od): called still, they are those of classes that hold an
// object and do nothing themselves; a destructor the source has does not say its base's, which would run twice.
CB_TEST("engine.native_cpp.destructors_the_compiler_made_are_destructors", [] {
    CB_WINDOWS_ONLY("it runs Visual C++ and the programs");
    std::optional<config::Config> config;
    if (!ready(config)) return;
    fs::ScopedTempDir state("cb-native-cpp-state");
    const fs::ScopedEnv scoped("CB_STATE", fs::to_text(state.path()));
    LaneKit kit(config::Config::load(config->checkout_root()));
    std::string text;
    const Measured m = measure(kit, "holders_vc4_Od", "x86", &text);
    std::size_t plain = 0;   // (`sub_0011A0(self) { ((Window *)(self))->Window::~Window(); .. }`)
    for (std::size_t at = text.find("->Window::~Window()"); at != std::string::npos; at = text.find("->Window::~Window()", at + 1)) ++plain;
    CB_CHECK_EQ(plain, std::size_t{0});
    CB_CHECK(m.compiled);
    CB_CHECK(m.same);
});

// What a function built without optimisation gives back (results.cpp, Visual C++ 4.0 /Od): the variable it was kept in first, with the value that had before;
// a short or a char where the code sets only that part of the register; and nothing where the code says so.
CB_TEST("engine.native_cpp.what_unoptimised_functions_give_back_is_as_it_was", [] {
    CB_WINDOWS_ONLY("it runs Visual C++ and the programs");
    std::optional<config::Config> config;
    if (!ready(config)) return;
    fs::ScopedTempDir state("cb-native-cpp-state");
    const fs::ScopedEnv scoped("CB_STATE", fs::to_text(state.path()));
    const fs::ScopedEnv old("CB_CPP_BEFORE_1998", "1");
    LaneKit kit(config::Config::load(config->checkout_root()));
    std::string text;
    const Measured m = measure(kit, "results_vc4_Od", "x86", &text);
    CB_CHECK(text.find("unsigned short result = 7;") != std::string::npos);   // halved
    CB_CHECK(text.find("return result;") != std::string::npos);
    CB_CHECK(text.find(" && ") != std::string::npos && text.find(" ? ") != std::string::npos);   // inside: one way out for both values
    CB_CHECK(text.find("CONCAT") == std::string::npos);
    CB_CHECK(m.compiled);
    CB_CHECK(m.same);
});

// How they leave (`goto done;`, `return;` in a condition), what they compare with its sign, and a POINT handed to the system.
CB_TEST("engine.native_cpp.unoptimised_functions_leave_and_compare_as_they_did", [] {
    CB_WINDOWS_ONLY("it runs Visual C++ and the programs");
    std::optional<config::Config> config;
    if (!ready(config)) return;
    fs::ScopedTempDir state("cb-native-cpp-state");
    const fs::ScopedEnv scoped("CB_STATE", fs::to_text(state.path()));
    const fs::ScopedEnv old("CB_CPP_BEFORE_1998", "1");
    LaneKit kit(config::Config::load(config->checkout_root()));
    std::string text;
    const Measured m = measure(kit, "leaving_vc4_Od", "x86", &text);
    std::size_t gotos = 0;
    for (std::size_t at = text.find("goto done;"); at != std::string::npos; at = text.find("goto done;", at + 1)) ++gotos;
    CB_CHECK_EQ(gotos, std::size_t{2});   // open, close
    CB_CHECK(text.find("return;") != std::string::npos);   // lock
    CB_CHECK(text.find("(__stdcall *)(unsigned int, cb_pair))PtInRect)(") != std::string::npos);   // inside
    CB_CHECK(text.find("pair = ") != std::string::npos);
    CB_CHECK(std::regex_search(text, std::regex(R"(\(\(unsigned int\)\(\w+\)\) > 0)")));   // steps
    CB_CHECK(m.compiled);
    CB_CHECK(text.find("= printf(\"%s gone") == std::string::npos);   // (a destructor keeps nothing of its last call)
    CB_CHECK(m.same);   // (below, half: a member with a sign; steps: a variable of the program with one)
});

// The catches of a program of Visual C++ 4.0 (handlers.cpp), optimised and not: each in the function it is a part of, and where the function goes on behind it, which
// only the address the catch gives the runtime says: round a loop, behind the statement, or to a `return` nothing else of the function goes to.
CB_TEST("engine.native_cpp.the_code_behind_a_catch_is_where_it_was", [] {
    CB_WINDOWS_ONLY("it runs Visual C++ and the programs");
    std::optional<config::Config> config;
    if (!ready(config)) return;
    fs::ScopedTempDir state("cb-native-cpp-state");
    const fs::ScopedEnv scoped("CB_STATE", fs::to_text(state.path()));
    const fs::ScopedEnv old("CB_CPP_BEFORE_1998", "1");
    LaneKit kit(config::Config::load(config->checkout_root()));
    for (const char* build : {"handlers_vc4_O2", "handlers_vc4_Od"}) {
        std::string text;
        const Measured m = measure(kit, build, "x86", &text);
        CB_CHECK_EQ(m.tries, std::size_t{6});
        CB_CHECK_EQ(m.catches, std::size_t{7});   // count has two
        CB_CHECK(text.find("catch (...)") != std::string::npos && text.find("catch (Trouble *") != std::string::npos);
        CB_CHECK(text.find("could not be written") == std::string::npos && text.find("codebreaker_try_keeps") == std::string::npos);
        CB_CHECK(text.find("->Door::Door()") != std::string::npos);   // (its constructor, inlined where the object is shown as a structure)
        CB_CHECK(m.compiled);
        CB_CHECK(m.same);
    }
});

// Functions with a variable number of arguments (lists.cpp): `...` behind the last parameter with a name, the list from where that ends, and every caller's arguments whole.
CB_TEST("engine.native_cpp.a_function_with_a_variable_number_of_arguments_takes_them_all", [] {
    CB_WINDOWS_ONLY("it runs Visual C++ and the programs");
    std::optional<config::Config> config;
    if (!ready(config)) return;
    fs::ScopedTempDir state("cb-native-cpp-state");
    const fs::ScopedEnv scoped("CB_STATE", fs::to_text(state.path()));
    const fs::ScopedEnv old("CB_CPP_BEFORE_1998", "1");
    LaneKit kit(config::Config::load(config->checkout_root()));
    for (const char* build : {"lists_vc4_O2", "lists_vc4_Od"}) {
        std::string text;
        const Measured m = measure(kit, build, "x86", &text);
        std::size_t open = 0;
        for (std::size_t at = text.find(", ...) {"); at != std::string::npos; at = text.find(", ...) {", at + 1)) ++open;
        CB_CHECK_EQ(open, std::size_t{3});   // note, say and sum
        CB_CHECK(m.compiled);
        CB_CHECK(m.same);
    }
});

// A function that returns an object is given the place for it, and gives it back: it is written as returning the object, and a caller that used the object in one
// statement uses it there. (name, first, most and number return one; only the number asked for in the last printf is used past its statement.)
CB_TEST("engine.native_cpp.a_function_that_returns_an_object_is_written_as_returning_it", [] {
    CB_WINDOWS_ONLY("it runs Visual C++ and the programs");
    std::optional<config::Config> config;
    if (!ready(config)) return;
    fs::ScopedTempDir state("cb-native-cpp-state");
    const fs::ScopedEnv scoped("CB_STATE", fs::to_text(state.path()));
    const fs::ScopedEnv old("CB_CPP_BEFORE_1998", "1");
    LaneKit kit(config::Config::load(config->checkout_root()));
    for (const char* build : {"values_vc4_O2", "values_vc4_Od"}) {
        std::string text;
        const Measured m = measure(kit, build, "x86", &text);
        const auto count = [&](std::string_view what) {
            std::size_t n = 0;
            for (std::size_t at = text.find(what); at != std::string::npos; at = text.find(what, at + 1)) ++n;
            return n;
        };
        CB_CHECK_EQ(count("return Class_001000("), std::size_t{3});   // name, first and number: the object made where it is returned
        // (the class's `operator const char *`, on an object with no name; in _Od only where the end of that inline function is sure to be this one's)
        CB_CHECK(count(")->first_word()") >= (std::string(build) == "values_vc4_O2" ? 6u : 2u));
        CB_CHECK(m.compiled);
        CB_CHECK(m.same);
    }
});

// The C++ library's string and vector: the compiler's own code for their members is identified by signature (the probe program's, built by the same
// toolset: config/symbols/runtime_signatures.json) and a call of it is written as the library's (config/symbols/std_calls.txt), not decompiled.
CB_TEST("engine.native_cpp.std_string_and_vector_come_back_as_library_calls_that_behave_the_same", [] {
    CB_WINDOWS_ONLY("it runs Visual C++ and the programs");
    std::optional<config::Config> config;
    if (!ready(config)) return;
    fs::ScopedTempDir state("cb-native-cpp-state");
    const fs::ScopedEnv scoped("CB_STATE", fs::to_text(state.path()));
    LaneKit kit(*config);
    for (const char* build : {"strings_x64_Od", "strings_x86_Od"}) {
        const Measured m = measure(kit, build, std::string(build).find("x86") != std::string::npos ? "x86" : "x64");
        CB_CHECK(m.library >= 10);   // greet, total and main use a string or a vector at a dozen places
        CB_CHECK(m.compiled);
        CB_CHECK(m.same);
    }
});

// Every function the engine decompiled is in the C++ the program comes back as, or is left out for a reason the lane says (the runtime's, the start-up code's, a
// catch's funclet): none is "unaccounted" (a function the engine decompiled that the unit neither holds nor leaves out). A function the typed tree could not make
// compile is still there, as a stub (its C in a comment). A program with no class of its own (strings.cpp: free functions and std::string) is C++ too, a .cpp with all its functions.
CB_TEST("engine.native_cpp.every_function_of_the_program_is_in_the_c_plus_plus", [] {
    CB_WINDOWS_ONLY("it reads Windows programs");
    std::optional<config::Config> config;
    if (!ready(config)) return;
    fs::ScopedTempDir state("cb-native-cpp-state");
    const fs::ScopedEnv scoped("CB_STATE", fs::to_text(state.path()));
    LaneKit kit(*config);
    fs::ScopedTempDir dir("cb-native-cpp");
    struct Program {
        const char* path;
        const char* name;
    };
    for (const Program p : {Program{"decompile/testdata/native_cpp/zoo_x64_Od.exe", "zoo_x64_Od"}, Program{"decompile/testdata/native_cpp/zoo_x86_O2.exe", "zoo_x86_O2"},
                            Program{"decompile/testdata/native_cpp/catches_x64_O2.exe", "catches_x64_O2"}, Program{"decompile/testdata/native_cpp/strings_x64_Od.exe", "strings_x64_Od"},
                            Program{"decompile/testdata/native_cpp/strings_x86_Od.exe", "strings_x86_Od"}, Program{"decompile/testdata/native_cpp/errors_x64_Od.exe", "errors_x64_Od"},
                            Program{"formats/testdata/language/msvc2017_mixed.exe", "msvc2017_mixed"}}) {
        const stdfs::path exe = dir.path() / (std::string(p.name) + ".exe");
        stdfs::copy_file(testing::data_path(p.path), exe, stdfs::copy_options::overwrite_existing);
        const decompile::decompiler::AsC c = kit.decompiler().as_c(exe);
        std::size_t unaccounted = 0;
        for (const std::string& o : c.omitted)
            if (o.find(": unaccounted") != std::string::npos) ++unaccounted;
        std::cout << std::format("native_cpp {}: {} functions, {} written ({} kept as C, {} of them raw C text), {} left out, {} unaccounted\n", p.name, c.decompiled, c.written, c.kept_as_c + c.kept_raw, c.kept_raw, c.omitted.size(), unaccounted);
        CB_CHECK(c.text.find("A C++ program recovered") != std::string::npos);   // (C++: a .cpp, whatever the program holds)
        CB_CHECK(c.written > 0);
        CB_CHECK_EQ(unaccounted, std::size_t{0});
        if (std::string(p.name) == "msvc2017_mixed") CB_CHECK_EQ(c.kept_raw, std::size_t{0});   // (the C runtime is identified, the register values and instructions are written; the older Universal CRT's x87 pow is a row learned from this program, its name proved by engine.ucrt_pow)
    }
});

// A C program is not C++: no run-time type information, no imports of the C++ runtime, no decorated names. It comes back as C, every function of it.
CB_TEST("engine.native_cpp.a_c_program_stays_c", [] {
    CB_WINDOWS_ONLY("it reads a Windows program");
    std::optional<config::Config> config;
    if (!ready(config)) return;
    fs::ScopedTempDir state("cb-native-cpp-state");
    const fs::ScopedEnv scoped("CB_STATE", fs::to_text(state.path()));
    LaneKit kit(*config);
    fs::ScopedTempDir dir("cb-native-cpp");
    const stdfs::path exe = dir.path() / "msvc_c_md.exe";
    stdfs::copy_file(testing::data_path("formats/testdata/language/msvc_c_md.exe"), exe);
    const decompile::decompiler::AsC c = kit.decompiler().as_c(exe);
    CB_CHECK(c.text.find("A C++ program recovered") == std::string::npos);
    CB_CHECK_EQ(c.written, std::size_t{0});
});
