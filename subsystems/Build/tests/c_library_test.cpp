#include "build/c_library.hpp"

#include <algorithm>
#include <charconv>
#include <filesystem>
#include <format>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "build/own_tools.hpp"
#include "core/fs.hpp"
#include "core/process.hpp"
#include "core/sys.hpp"
#include "core/testing.hpp"
#include "core/testing_work.hpp"

using namespace cb;
namespace own_tools = cb::build::own_tools;
namespace c_library = cb::build::c_library;

namespace {

// A folder with our headers in include, and one of our sources beside it.
std::filesystem::path folder_with(std::string_view name, std::string_view source) {
    const std::filesystem::path path = testing::work_path("c-library") / name;
    std::error_code error;
    std::filesystem::remove_all(path, error);
    for (const c_library::File& h : c_library::headers()) {
        const std::filesystem::path file = path / "include" / h.name;
        std::filesystem::create_directories(file.parent_path());
        fs::write_text(file, h.text);
    }
    fs::write_text(path / source, fs::read_text(testing::data_path("build/testdata/c_library") / source));
    return path;
}

using Words = std::vector<std::string>;

void tool(own_tools::Tool which, const Words& words, const std::filesystem::path& dir) {
    const build::ToolOutcome done = own_tools::run(which, build::Processor::i386, words, dir, {{"INCLUDE", fs::to_text(dir / "include")}});
    CB_CHECK_EQ(done.exit_code, 0);
    if (done.exit_code != 0) CB_CHECK_EQ(done.out, "");
}

// KERNEL32.lib with the functions that these symbols name (_ReadFile@20): the librarian sees by functions of such arguments how they are called.
void make_kernel32(const std::set<std::string>& symbols, const std::filesystem::path& dir) {
    std::string functions, names = "LIBRARY KERNEL32\nEXPORTS\n";
    for (std::string symbol : symbols) {
        if (symbol.starts_with("__imp_")) symbol.erase(0, 6);
        const std::size_t at = symbol.find('@');
        if (at == std::string::npos || functions.find(" " + symbol.substr(1, at - 1) + "(") != std::string::npos) continue;
        int bytes = 0;
        std::from_chars(symbol.data() + at + 1, symbol.data() + symbol.size(), bytes);
        std::string parameters = bytes == 0 ? "void" : "int a0";
        for (int i = 1; i < bytes / 4; ++i) parameters += std::format(", int a{}", i);
        const std::string name = symbol.substr(1, at - 1);
        functions += std::format("int __stdcall {}({}) {{ return 0; }}\n", name, parameters);
        names += std::format(" {}\n", name);
    }
    fs::write_text(dir / "system.c", functions);
    fs::write_text(dir / "system.def", names);
    tool(own_tools::Tool::Compiler, {"/nologo", "/c", "/Zl", "system.c"}, dir);
    tool(own_tools::Tool::Librarian, {"/nologo", "/machine:ix86", "/def:system.def", "/out:system.lib", "system.obj"}, dir);
}

// The program `name`.c with our headers and as much of our library as it needs, as `name`.exe in the folder that comes back.
std::filesystem::path program(const std::string& name) {
    const std::filesystem::path dir = folder_with(name, name + ".c");
    for (const char* header : {"show.h"}) fs::write_text(dir / header, fs::read_text(testing::data_path("build/testdata/c_library") / header));
    tool(own_tools::Tool::Compiler, {"/nologo", "/c", "/W3", "/WX", "/Zl", name + ".c"}, dir);
    std::vector<Bytes> objects = {fs::read_file(dir / (name + ".obj"))};
    std::set<std::string> wanted = c_library::missing(objects);
    wanted.insert("_mainCRTStartup");
    Words line = {"/nologo", "/subsystem:console", "/nodefaultlib", "/out:" + name + ".exe", name + ".obj"};
    for (const c_library::Object& object : c_library::needed(wanted, c_library::System::Win32)) {
        const std::string file = std::format("library{}.obj", objects.size());
        fs::write_file(dir / file, object.bytes);
        objects.push_back(object.bytes);
        line.push_back(file);
    }
    make_kernel32(c_library::missing(objects), dir);
    line.push_back("system.lib");
    tool(own_tools::Tool::Linker, line, dir);
    return dir;
}

// "exit N" and what it wrote, a line's end as \n.
std::string output_of(const std::filesystem::path& dir, const std::string& name, const std::string& arguments = {}, const std::map<std::string, std::string>& environment = {}) {
    process::ProcessSpec spec;
    spec.argv = {fs::to_text(dir / (name + ".exe"))};
    spec.as_written = arguments;
    spec.env = environment;
    spec.cwd = dir;
    const process::ProcessResult done = process::run(spec);
    std::string text(done.out.begin(), done.out.end());
    std::erase(text, '\r');
    return std::format("exit {}\n{}", done.exit_code, text);
}

}  // namespace

// (the sizes, offsets and limits are checked by the source itself)
CB_TEST("c_library.the_headers_without_functions", [] {
    if (!own_tools::available()) return;       // (the build tools are not in this system's kernel)
    const std::filesystem::path dir = folder_with("headers", "headers.c");
    const auto compiled = [&](build::Processor target, std::vector<std::string> words) {
        words.insert(words.begin(), {"/nologo", "/c", "/W3", "/WX"});
        words.push_back("headers.c");
        const build::ToolOutcome done = own_tools::run(own_tools::Tool::Compiler, target, words, dir, {{"INCLUDE", fs::to_text(dir / "include")}});
        CB_CHECK_EQ(done.out, "headers.c\n");
        CB_CHECK_EQ(done.exit_code, 0);
    };
    for (const char* language : {"/TC", "/TP"}) {
        for (const char* how : {"/Za", "/Gz", "/Gr", "/J"}) compiled(build::Processor::i386, {language, how});
        for (const char* how : {"/AS", "/AM", "/AC", "/AL", "/Za", "/Gc"}) compiled(build::Processor::i86, {language, how});
    }
});

// The first line of a source is what the library is searched by: it names what the object has, and nothing twice.
CB_TEST("c_library.each_source_names_what_it_gives", [] {
    if (!own_tools::available()) return;
    std::set<std::string> all, files;
    for (const c_library::Source& source : c_library::sources(c_library::System::Win32)) {
        CB_CHECK(!source.gives.empty());
        CB_CHECK(files.insert(std::filesystem::path(source.name).filename().string()).second);
        for (const std::string& name : source.gives)
            if (!all.insert(name).second) CB_CHECK_EQ(source.name, "gives " + name + " a second time");
    }
    std::set<std::string> symbols;
    for (const std::string& name : all) symbols.insert("_" + name);
    std::vector<Bytes> objects;
    std::set<std::string> alone;
    for (const c_library::Object& object : c_library::needed(symbols, c_library::System::Win32)) objects.push_back(object.bytes);
    CB_CHECK_EQ(objects.size(), files.size());
    // What no object has and none of the names promises is Windows' (a function with its arguments' size), and the program's main.
    for (const std::string& name : c_library::missing(objects))
        if (name != "_main" && name.find('@') == std::string::npos) CB_CHECK_EQ(name, "in the library");
    // ... and each promised name is there: an object that calls for it finds it.
    std::string calls;
    int i = 0;
    for (const std::string& name : all) calls += std::format("extern char {0}[]; char* c{1} = {0};\n", name, i++);
    const std::filesystem::path dir = testing::work_path("c-library") / "names";
    fs::write_text(dir / "names.c", calls);
    tool(own_tools::Tool::Compiler, {"/nologo", "/c", "/Zl", "names.c"}, dir);
    objects.push_back(fs::read_file(dir / "names.obj"));
    for (const std::string& name : c_library::missing(objects))
        if (name != "_main" && name.find('@') == std::string::npos) CB_CHECK_EQ(name, "given");
});

// What these write was recorded with Microsoft's library of Visual C++ 2.0.
CB_TEST("c_library.a_program_begins_and_ends", [] {
    if (!own_tools::available() || !sys::kWindows) return;
    const std::filesystem::path dir = program("start");
    const std::map<std::string, std::string> environment = {{"CBTB", "2"}, {"CBTA", "1 2"}};
    const auto run = [&](const std::string& arguments) { return output_of(dir, "start", arguments, environment); };
    CB_CHECK_EQ(run(""), "exit 5\n 1 1 1\nCBTA=1 2\nCBTB=2\nthree\ntwo\none\n");
    CB_CHECK_EQ(run("at-once x"), "exit 3\n<at-once><x> 3 1 1\nCBTA=1 2\nCBTB=2\n");
    CB_CHECK_EQ(run(R"(go-on "b c" d\\\"e "" \\f "g""h i)"), R"(exit 4
<go-on><b c><d\"e><><\\f><g"h><i> 8 1 1
CBTA=1 2
CBTB=2
three
two
one
still here
)");
});

CB_TEST("c_library.programs_do_as_with_microsofts", [] {
    if (!own_tools::available() || !sys::kWindows) return;
    for (const char* name : {"strings", "low_files"}) {
        const std::string expected = fs::read_text(testing::data_path("build/testdata/c_library") / (std::string(name) + ".expected"));
        CB_CHECK_EQ(output_of(program(name), name), expected);
    }
});

// Here it is on purpose not as with Microsoft's 2.0, which says that a file closed a second time was closed.
CB_TEST("c_library.a_file_closes_once", [] {
    if (!own_tools::available() || !sys::kWindows) return;
    CB_CHECK_EQ(output_of(program("close_twice"), "close_twice"), "exit 0\n 0 -1 9\n");
});
