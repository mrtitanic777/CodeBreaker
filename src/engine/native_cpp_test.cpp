// Tests of a native C++ program's way back to C++ (decompile/cpp_l2 -> the C++17 back end's "cpp" rules, docs/EMIT_ALL_LANGUAGES.md 4.1) on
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

#include "core/fs.hpp"
#include "core/testing.hpp"
#include "core/text.hpp"
#include "engine/lane_kit.hpp"

using namespace cb;
using namespace cb::engine;
namespace stdfs = std::filesystem;

namespace {

const char* const kVcvars = "C:\\Program Files\\Microsoft Visual Studio\\18\\Community\\VC\\Auxiliary\\Build\\vcvarsall.bat";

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
Measured measure(LaneKit& kit, const std::string& build, const std::string& arch) {
    Measured m;
    fs::ScopedTempDir dir("cb-native-cpp");
    const stdfs::path exe = dir.path() / (build + ".exe");
    stdfs::copy_file(testing::data_path("decompile/testdata/native_cpp/" + build + ".exe"), exe);
    const decompile::decompiler::AsC c = kit.decompiler().as_c(exe);
    const stdfs::path cpp = dir.path() / (build + ".cpp");
    fs::write_text(cpp, c.text);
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
    const std::string command = std::string("cmd /c \"\"") + kVcvars + "\" " + arch + " >nul 2>&1 && cl /nologo /std:c++17 /EHsc /MD /w /Fe:\"" + fs::to_text(re) +
                                "\" /Fo:\"" + fs::to_text(dir.path()) + "\\\\\" \"" + fs::to_text(cpp) + "\" > \"" + fs::to_text(dir.path() / "cl.log") + "\" 2>&1\"";
    std::system(command.c_str());
    m.compiled = stdfs::exists(re);
    if (m.compiled) m.same = run_text(re) == run_text(exe);
    std::cout << std::format("native_cpp {}: {} classes, {} members, compiles {}, behaves the same {}\n", build, m.classes, m.members, m.compiled ? "yes" : "no",
                             m.same ? "yes" : "no");
    return m;
}

bool ready(std::optional<config::Config>& config) {
    if (!stdfs::exists(kVcvars)) {
        std::cout << "SKIP Visual C++ is not installed\n";
        return false;
    }
    try {
        config = config::Config::load(config::current().main_checkout());
    } catch (const Error&) {
        std::cout << "SKIP no settings\n";
        return false;
    }
    return true;
}

}  // namespace

CB_TEST("engine.native_cpp.an_x64_program_comes_back_as_classes_that_compile_and_behave_the_same", [] {
    CB_WINDOWS_ONLY("it runs Visual C++ and the programs");
    std::optional<config::Config> config;
    if (!ready(config)) return;
    fs::ScopedTempDir state("cb-native-cpp-state");
    const fs::ScopedEnv scoped("CB_STATE", fs::to_text(state.path()));
    LaneKit kit(config::Config::load(config->checkout_root()));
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
    LaneKit kit(config::Config::load(config->checkout_root()));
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
    LaneKit kit(config::Config::load(config->checkout_root()));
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

// The C++ library's string and vector: the compiler's own code for their members is identified by signature (the probe program's, built by the same
// toolset: config/symbols/runtime_signatures.json) and a call of it is written as the library's (config/symbols/std_calls.txt), not decompiled.
CB_TEST("engine.native_cpp.std_string_and_vector_come_back_as_library_calls_that_behave_the_same", [] {
    CB_WINDOWS_ONLY("it runs Visual C++ and the programs");
    std::optional<config::Config> config;
    if (!ready(config)) return;
    fs::ScopedTempDir state("cb-native-cpp-state");
    const fs::ScopedEnv scoped("CB_STATE", fs::to_text(state.path()));
    const fs::ScopedEnv std_route("CB_CPP_STD", "1");   // (a program without a class of its own comes back as C++ only when asked)
    LaneKit kit(config::Config::load(config->checkout_root()));
    for (const char* build : {"strings_x64_Od", "strings_x86_Od"}) {
        const Measured m = measure(kit, build, std::string(build).find("x86") != std::string::npos ? "x86" : "x64");
        CB_CHECK(m.library >= 10);   // greet, total and main use a string or a vector at a dozen places
        CB_CHECK(m.compiled);
        CB_CHECK(m.same);
    }
});

// A program the class model does not hold whole comes back as C, every function of it: a program with no class of its own (strings.cpp) is written as C++ only when asked.
CB_TEST("engine.native_cpp.a_program_without_classes_of_its_own_comes_back_whole_as_c_unless_asked", [] {
    CB_WINDOWS_ONLY("it reads a Windows program");
    std::optional<config::Config> config;
    if (!ready(config)) return;
    fs::ScopedTempDir state("cb-native-cpp-state");
    const fs::ScopedEnv scoped("CB_STATE", fs::to_text(state.path()));
    LaneKit kit(config::Config::load(config->checkout_root()));
    fs::ScopedTempDir dir("cb-native-cpp");
    const stdfs::path exe = dir.path() / "strings_x64_Od.exe";
    stdfs::copy_file(testing::data_path("decompile/testdata/native_cpp/strings_x64_Od.exe"), exe);
    const decompile::decompiler::AsC c = kit.decompiler().as_c(exe);
    CB_CHECK(c.text.find("A C++ program recovered") == std::string::npos);   // (C: the plain functions are all there)
    CB_CHECK(c.text.find("sub_001000") != std::string::npos);
    CB_CHECK(c.text.find("sub_0010E0") != std::string::npos);
});
