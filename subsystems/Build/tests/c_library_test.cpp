#include "build/c_library.hpp"

#include <algorithm>
#include <charconv>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <format>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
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

struct Kind {
    std::string start = "_mainCRTStartup", subsystem = "/subsystem:console", ending = ".exe";
};

// The program `name`.c with our headers and as much of our library as it needs, as `name`.exe in the folder that comes back.
std::filesystem::path program(const std::string& name, const std::string& how = "/Od", const Kind& kind = {}) {
    const std::filesystem::path dir = folder_with(name, name + ".c");
    for (const char* header : {"show.h"}) fs::write_text(dir / header, fs::read_text(testing::data_path("build/testdata/c_library") / header));
    tool(own_tools::Tool::Compiler, {"/nologo", "/c", "/W3", "/WX", "/Zl", how, name + ".c"}, dir);
    std::vector<Bytes> objects = {fs::read_file(dir / (name + ".obj"))};
    Words line = {"/nologo", kind.subsystem, "/nodefaultlib", "/out:" + name + kind.ending, name + ".obj"};
    for (const c_library::Object& object : c_library::needed(std::vector<Bytes>(objects), {kind.start}, c_library::System::Win32)) {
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
    spec.err = process::Capture::Merge;
    spec.process_limit = 8;                     // (some start others: a fault there must not fill the computer)
    spec.timeout = std::chrono::minutes(2);
    const std::filesystem::path input = testing::data_path("build/testdata/c_library") / (name + ".in");
    if (std::filesystem::exists(input)) spec.stdin_data = fs::read_file(input);
    const process::ProcessResult done = process::run(spec);
    std::string text(done.out.begin(), done.out.end());
    std::erase(text, '\r');
    if (const std::string drive = fs::to_text(std::filesystem::absolute(dir).root_name()); name == "folders" && drive.size() == 2) {   // (a file's device is its drive: recorded on C:, 2)
        const std::string here = std::format("dev {} ", (drive[0] | 0x20) - 'a');
        for (std::size_t at = 0; here != "dev 0 " && (at = text.find(here, at)) != std::string::npos; at += 6) text.replace(at, here.size(), "dev 2 ");
    }
    return std::format("exit {}\n{}", done.exit_code, text);
}

// `text` is `wanted`, but that a number written as the two halves of its bits (3feaed54.8f090cee) may be its neighbor: the processor's own FYL2X,
// F2XM1 and FSIN leave the last bit to its maker, and these were recorded on one of AMD's.
std::string with_the_last_bits_of(const std::string& text, const std::string& wanted) {
    const auto bits = [](std::string_view word) -> std::optional<std::uint64_t> {
        const std::size_t dot = word.find('.');
        if (dot == std::string_view::npos || dot == 0 || dot > 8 || word.size() - dot > 9) return std::nullopt;
        std::uint32_t high = 0, low = 0;
        const char* const at = word.data();
        const char* const end = at + word.size();
        if (std::from_chars(at, at + dot, high, 16).ptr != at + dot || std::from_chars(at + dot + 1, end, low, 16).ptr != end) return std::nullopt;
        return std::uint64_t{high} << 32 | low;
    };
    std::string out;
    std::size_t a = 0, b = 0;
    while (a < text.size() && b < wanted.size()) {
        const std::size_t a_end = std::min(text.find_first_of(" \n", a), text.size()), b_end = std::min(wanted.find_first_of(" \n", b), wanted.size());
        const std::string_view mine = std::string_view(text).substr(a, a_end - a), other = std::string_view(wanted).substr(b, b_end - b);
        const auto x = bits(mine), y = bits(other);
        out += x && y && (*x - *y == 1 || *y - *x == 1) ? other : mine;
        if (a_end < text.size()) out += text[a_end];
        a = a_end + 1;
        b = b_end + 1;
    }
    return a < text.size() ? out + text.substr(a) : out;
}

// What the program wrote with Microsoft's library.
std::string recorded(const std::string& name) { return fs::read_text(testing::data_path("build/testdata/c_library") / (name + ".expected")); }

}  // namespace

// (the sizes, offsets and limits are checked by the source itself)
CB_TEST("c_library.the_headers", [] {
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
        for (const char* how : {"/Za", "/J"}) compiled(build::Processor::i386, {language, how});
        // (in C the compiler takes no other declaration of _alloca than one of the usual convention, which these change)
        for (const char* how : {"/Gz", "/Gr"}) compiled(build::Processor::i386, {language, how});
        for (const char* how : {"/AS", "/AM", "/AC", "/AL", "/Za", "/Gc"}) compiled(build::Processor::i86, {language, how});
    }
});

// A program may include any one of them and no other.
CB_TEST("c_library.each_header_stands_alone", [] {
    if (!own_tools::available()) return;
    const std::filesystem::path dir = folder_with("headers", "headers.c"), include = dir / "include";
    for (const auto& entry : std::filesystem::recursive_directory_iterator(include)) {
        const std::string name = fs::to_text(entry.path().lexically_relative(include));
        if (!entry.is_regular_file() || name.starts_with('_') || name == "bios.h") continue;     // (that one is for 16 bits alone)
        std::string slashed = name;
        std::ranges::replace(slashed, '\\', '/');
        fs::write_text(dir / "alone.c", "#include <" + slashed + ">\n");
        for (const char* language : {"/TC", "/TP"}) {
            const build::ToolOutcome done = own_tools::run(own_tools::Tool::Compiler, build::Processor::i386, {"/nologo", "/c", "/W3", "/WX", language, "alone.c"}, dir, {{"INCLUDE", fs::to_text(include)}});
            if (done.exit_code != 0) CB_CHECK_EQ(slashed, done.out);
        }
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
    for (const c_library::Object& object : c_library::needed({}, symbols, c_library::System::Win32)) objects.push_back(object.bytes);
    CB_CHECK_EQ(objects.size(), files.size());
    // What no object has and none of the names promises is Windows' (a function with its arguments' size), and the program's main.
    for (const std::string& name : c_library::missing(objects))
        if (name != "_main" && name != "_wmain" && name.find('@') == std::string::npos) CB_CHECK_EQ(name, "in the library");   // (_WinMain@16 is the program's, too)
    // ... and each promised name is there: an object that calls for it finds it.
    std::string calls;
    int i = 0;
    for (const std::string& name : all)          // (C has no way to name one with its arguments' size, as DllMain@12 is)
        if (name.find('@') == std::string::npos) calls += std::format("extern char {0}[]; char* c{1} = {0};\n", name, i++);
    const std::filesystem::path dir = testing::work_path("c-library") / "names";
    fs::write_text(dir / "names.c", calls);
    tool(own_tools::Tool::Compiler, {"/nologo", "/c", "/Zl", "names.c"}, dir);
    objects.push_back(fs::read_file(dir / "names.obj"));
    for (const std::string& name : c_library::missing(objects))
        if (name != "_main" && name != "_wmain" && name.find('@') == std::string::npos) CB_CHECK_EQ(name, "given");
});

// The same in 16 bits, for DOS and for Windows: near and far code and data.
CB_TEST("c_library.each_source_names_what_it_gives_in_16_bits", [] {
    if (!own_tools::available()) return;
    for (const c_library::System system : {c_library::System::Dos, c_library::System::Windows16, c_library::System::Windows16Library}) {
        std::set<std::string> all, files, symbols;
        for (const c_library::Source& source : c_library::sources(system)) {
            CB_CHECK(!source.gives.empty());
            if (!files.insert(std::filesystem::path(source.name).filename().string()).second) CB_CHECK_EQ(source.name, "of another name");
            for (const std::string& name : source.gives) {
                if (!all.insert(name).second) CB_CHECK_EQ(source.name, "gives " + name + " a second time");
                symbols.insert(name.starts_with('@') ? name.substr(1) : "_" + name);
            }
        }
        for (const char model : {'S', 'L'}) {
            std::vector<Bytes> objects;
            for (const c_library::Object& object : c_library::needed({}, symbols, {system, model})) objects.push_back(object.bytes);
            CB_CHECK(objects.size() >= files.size());
            // (what is left is the program's main, the two ends of the data that the linker names, and Windows' functions, which are of Pascal's kind: in capital
            // letters. __fpMath is that of WIN87EM.DLL)
            for (const std::string& name : c_library::missing(objects))
                if (name != "_main" && name != "_edata" && name != "_end" && !(c_library::is_windows16(system) && name == "__fpMath") &&
                    name.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_") != std::string::npos) CB_CHECK_EQ(name, "in the library");
        }
    }
});

// A program may have a function of its own by any name that standard C does not keep for itself, and in practice also in place of a standard one: its own
// strdup, its own malloc. So such names stand alone in their objects, and nothing else of the library asks for the older names (config/clib/source/library.h).
CB_TEST("c_library.a_program_may_have_names_of_its_own", [] {
    if (!own_tools::available()) return;
    static const std::set<std::string> kStandard = {
        "abort", "abs", "acos", "asctime", "asin", "atan", "atan2", "atexit", "atof", "atoi", "atol", "bsearch", "calloc", "ceil", "clearerr", "clock", "cos", "cosh", "ctime",
        "difftime", "div", "exit", "exp", "fabs", "fclose", "feof", "ferror", "fflush", "fgetc", "fgetpos", "fgets", "floor", "fmod", "fopen", "fprintf", "fputc", "fputs", "fread",
        "free", "freopen", "frexp", "fscanf", "fseek", "fsetpos", "ftell", "fwrite", "getc", "getchar", "getenv", "gets", "gmtime", "isalnum", "isalpha", "iscntrl", "isdigit",
        "isgraph", "islower", "isprint", "ispunct", "isspace", "isupper", "isxdigit", "labs", "ldexp", "ldiv", "localeconv", "localtime", "log", "log10", "longjmp", "malloc",
        "mblen", "mbstowcs", "mbtowc", "memchr", "memcmp", "memcpy", "memmove", "memset", "mktime", "modf", "perror", "pow", "printf", "putc", "putchar", "puts", "qsort", "raise",
        "rand", "realloc", "remove", "rename", "rewind", "scanf", "setbuf", "setjmp", "setlocale", "setvbuf", "signal", "sin", "sinh", "sprintf", "sqrt", "srand", "sscanf",
        "strcat", "strchr", "strcmp", "strcoll", "strcpy", "strcspn", "strerror", "strftime", "strlen", "strncat", "strncmp", "strncpy", "strpbrk", "strrchr", "strspn", "strstr",
        "strtod", "strtok", "strtol", "strtoul", "strxfrm", "system", "tan", "tanh", "time", "tmpfile", "tmpnam", "tolower", "toupper", "ungetc", "va_arg", "vfprintf", "vprintf",
        "vsprintf", "wcstombs", "wctomb",
        // (the wide ones, of the amendment to it)
        "fgetwc", "fgetws", "fputwc", "fputws", "fwprintf", "fwscanf", "getwc", "getwchar", "putwc", "putwchar", "swprintf", "swscanf", "ungetwc", "vfwprintf", "vswprintf", "vwprintf",
        "wprintf", "wscanf", "iswalnum", "iswalpha", "iswcntrl", "iswctype", "iswdigit", "iswgraph", "iswlower", "iswprint", "iswpunct", "iswspace", "iswupper", "iswxdigit", "towlower", "towupper",
        "wcscat", "wcschr", "wcscmp", "wcscoll", "wcscpy", "wcscspn", "wcslen", "wcsncat", "wcsncmp", "wcsncpy", "wcspbrk", "wcsrchr", "wcsspn", "wcsstr", "wcstod", "wcstok",
        "wcstol", "wcstoul", "wcsxfrm", "wcsftime"};
    static const std::set<std::string> kSystems = {"main", "wmain", "errno", "mainCRTStartup", "WinMainCRTStartup", "wmainCRTStartup", "wWinMainCRTStartup", "DllMain@12"};       // (what the start and the compiler agree on)
    std::map<std::string, std::vector<std::string>> gives;
    std::set<std::string> symbols;
    for (const c_library::Source& source : c_library::sources(c_library::System::Win32)) {
        gives[source.name] = source.gives;
        for (const std::string& name : source.gives) symbols.insert("_" + name);
        const bool is_old = source.name.starts_with("old_names/") || source.name.find("/old/") != std::string::npos;
        for (const std::string& name : source.gives) {
            const bool has_place = name.starts_with('_') || kSystems.contains(name) || (is_old ? !kStandard.contains(name) : kStandard.contains(name));
            if (!has_place) CB_CHECK_EQ(source.name, "the wrong place for " + name);
            if (is_old || kStandard.contains(name)) CB_CHECK_EQ(source.gives.size(), 1u);
        }
    }
    for (const c_library::Object& object : c_library::needed({}, symbols, c_library::System::Win32)) {
        const bool is_plain = !gives[object.source][0].starts_with('_') && !kSystems.contains(gives[object.source][0]);
        for (const std::string& symbol : c_library::missing(std::vector<Bytes>{object.bytes})) {
            const std::string name = symbol.substr(1);
            if (symbol.find('@') != std::string::npos || name.starts_with('_') || kSystems.contains(name)) continue;
            if (is_plain || !kStandard.contains(name)) CB_CHECK_EQ(object.source, "asks for " + name);
        }
    }
});

// Nothing stays in the temporary folder.
CB_TEST("c_library.nothing_stays_behind", [] {
    if (!own_tools::available()) return;
    const fs::ScopedTempDir place("cb-clib-test");
    const std::string folder = fs::to_text(place.path());
    const fs::ScopedEnv windows("TMP", folder), older("TEMP", folder), others("TMPDIR", folder);
    CB_CHECK(!c_library::needed({}, {"_strlen"}, c_library::System::Win32).empty());
    // (the program's own folder for such files goes when the program ends, with the lock beside it)
    int files = 0;
    for (const auto& entry : std::filesystem::recursive_directory_iterator(place.path()))
        if (entry.is_regular_file() && entry.path().extension() != ".lock") ++files;
    CB_CHECK_EQ(files, 0);
});

CB_TEST("c_library.a_program_with_names_of_its_own_links_and_runs", [] {
    if (!own_tools::available() || !sys::kWindows) return;
    CB_CHECK_EQ(output_of(program("own_names"), "own_names"), "exit 0\n 0 [copied< 0>] 1 1aabcdf 2 3 3 98mine 1 47\n 1\n 1\n47 by stdio\n");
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
    for (const std::string name : {"strings", "low_files", "numbers", "program", "print", "scan", "streams", "order", "times", "folders", "math", "math_direct", "math_errors", "arithmetic", "signals", "country", "frames", "threads", "sharing", "more", "helpers", "wide_strings", "wide_format", "wide_streams", "wide_files", "multibyte", "few", "floating_filter", "bessel"}) {
        const std::string out = output_of(program(name), name);
        CB_CHECK_EQ(name.starts_with("math") || name == "bessel" ? with_the_last_bits_of(out, recorded(name)) : out, recorded(name));
    }
    CB_CHECK_EQ(output_of(program("arithmetic", "/O2"), "arithmetic"), recorded("arithmetic"));
});

// Where Microsoft's does otherwise than C says or stops, and all characters there are.
CB_TEST("c_library.wide_texts_as_c_says", [] {
    if (!own_tools::available() || !sys::kWindows) return;
    for (const std::string name : {"wide_strings", "wide_format", "wide_streams", "wide_files"}) CB_CHECK_EQ(output_of(program(name), name, "all"), recorded(name + "_all"));
});

// The same for characters of one byte or two, and with half a character at the end of a text.
CB_TEST("c_library.multibyte_texts_end_where_they_end", [] {
    if (!own_tools::available() || !sys::kWindows) return;
    const std::filesystem::path dir = program("multibyte");
    for (const std::string words : {"all", "half"}) CB_CHECK_EQ(output_of(dir, "multibyte", words), recorded("multibyte_" + words));
});

// A program that goes on after a floating exception, with the number that its handler gives.
CB_TEST("c_library.a_program_goes_on_after_a_floating_exception", [] {
    if (!own_tools::available() || !sys::kWindows) return;
    CB_CHECK_EQ(output_of(program("floating_filter"), "floating_filter", "all"), recorded("floating_filter_all"));
});

// tchar.h: one source for all kinds of characters.
CB_TEST("c_library.one_source_for_all_kinds_of_texts", [] {
    if (!own_tools::available() || !sys::kWindows) return;
    CB_CHECK_EQ(output_of(program("generic_text"), "generic_text"), recorded("generic_text"));
    for (const char* how : {"/D_MBCS", "/DDIRECT"}) CB_CHECK_EQ(output_of(program("generic_text", how), "generic_text"), recorded("generic_text_multibyte"));
    CB_CHECK_EQ(output_of(program("generic_text", "/D_UNICODE", {"_wmainCRTStartup"}), "generic_text"), recorded("generic_text_wide"));
});

// The program starts itself as program.exe, in every way, in a folder of its own.
CB_TEST("c_library.programs_start_others", [] {
    if (!own_tools::available() || !sys::kWindows) return;
    const std::filesystem::path dir = program("starts"), own = dir / "own";
    std::filesystem::create_directories(own);
    std::filesystem::copy_file(dir / "starts.exe", own / "program.exe");
    CB_CHECK_EQ(output_of(own, "program", "", {{"SystemRoot", "C:\\Windows"}}), recorded("starts"));
});

// The same for one that begins with wmain, whose names, words and variables are of wide characters. With "all" some of them are in no code page.
CB_TEST("c_library.programs_with_wmain_start_others", [] {
    if (!own_tools::available() || !sys::kWindows) return;
    const std::filesystem::path dir = program("wide_programs", "/Od", {"_wmainCRTStartup"});
    for (const std::string words : {"", "all"}) {
        const std::filesystem::path own = dir / ("own" + words);
        std::filesystem::create_directories(own);
        std::filesystem::copy_file(dir / "wide_programs.exe", own / "program.exe");
        // (with nothing but what Windows itself wants, the command interpreter is found by its name)
        CB_CHECK_EQ(output_of(own, "program", words, {{"SystemRoot", "C:\\Windows"}, {"PATH", "C:\\Windows\\System32"}}), recorded(words.empty() ? "wide_programs" : "wide_programs_all"));
    }
});

CB_TEST("c_library.what_interrupts_a_program", [] {
    if (!own_tools::available() || !sys::kWindows) return;
    const std::filesystem::path dir = program("signals");
    std::string before = recorded("signals");
    before.replace(0, 6, "exit 3");
    const std::string end = "\nabnormal program termination\n";
    for (const char* aborts : {"a", "i"}) CB_CHECK_EQ(output_of(dir, "signals", aborts), before + end);
    CB_CHECK_EQ(output_of(dir, "signals", "n"), before + "Assertion failed: argc == 0, file signals.c, line 79\n" + end);
    for (const char* number : {"2", "4", "8", "11", "15", "21"}) CB_CHECK_EQ(output_of(dir, "signals", number), before);
});

CB_TEST("c_library.a_program_with_windows_begins", [] {
    if (!own_tools::available() || !sys::kWindows) return;
    const std::filesystem::path dir = program("win_main", "/Od", {"_WinMainCRTStartup", "/subsystem:windows", ".exe"});
    CB_CHECK_EQ(output_of(dir, "win_main"), "exit 0\n1 0 [] 1 1\nlast\n");
    CB_CHECK_EQ(output_of(dir, "win_main", R"(  a "b c"  d)"), "exit 10\n1 0 [a \"b c\"  d] 1 4 <a> <b c> <d>\nlast\n");
});

CB_TEST("c_library.a_program_with_windows_and_wide_words_begins", [] {
    if (!own_tools::available() || !sys::kWindows) return;
    const std::filesystem::path dir = program("wide_win_main", "/Od", {"_wWinMainCRTStartup", "/subsystem:windows", ".exe"});
    CB_CHECK_EQ(output_of(dir, "wide_win_main"), "exit 0\n1 0 [] 1 1 1\n");
    CB_CHECK_EQ(output_of(dir, "wide_win_main", "  a \"b c\"  \xc4\x81"), "exit 10\n1 0 [a \"b c\"  (0101)] 1 4 1 <a> <b c> <(0101)>\n");
});

CB_TEST("c_library.a_dll_begins_and_ends", [] {
    if (!own_tools::available() || !sys::kWindows) return;
    const std::filesystem::path dir = program("dll_host"), dll = program("dll", "/Od", {"__DllMainCRTStartup@12", "/dll", ".dll"});
    std::filesystem::copy_file(dll / "dll.dll", dir / "dll.dll");
    const std::string once = "DllMain 1 0\n1298\nDllMain 2 0\nDllMain 3 0\n", text = "kept\nand at its end\n";
    const std::string twice = once + "DllMain 0 0\nlast of the dll\nfreed 1\n" + text + once;
    CB_CHECK_EQ(output_of(dir, "dll_host"), "exit 0\n" + twice + "end\nDllMain 0 1\nlast of the dll\n");
    CB_CHECK_EQ(fs::read_text(dir / "dll.txt"), "kept\r\nand at its end\r\n");
    CB_CHECK_EQ(output_of(dir, "dll_host", "2"), "exit 9\n" + twice + "DllMain 0 1\n");
    CB_CHECK_EQ(output_of(dir, "dll_host", "3"), "exit 8\n" + twice + "last of the dll\nDllMain 0 1\n");
});

// 2.0 answers with the user's country and language; ours knows "C" alone, but the call must not fail.
CB_TEST("c_library.the_computers_own_country_is_c", [] {
    if (!own_tools::available() || !sys::kWindows) return;
    CB_CHECK_EQ(output_of(program("any_country"), "any_country"), "exit 0\nC C C\n");
});

// What standard C says, where Microsoft's 2.0 does something else: numbers from text and to it, exact to the last digit.
CB_TEST("c_library.numbers_are_exact", [] {
    if (!own_tools::available() || !sys::kWindows) return;
    CB_CHECK_EQ(output_of(program("numbers_exact"), "numbers_exact"), R"(exit 0
 0 1 0 1 1 1 -2147483648 0
 1128267776 1 1128267776 0 1128267776 0 0 1 0 0 0 1 1048575 -1
 1128267776 1
 0 1 100000000000000005551115123125782702118158340454101562500000 99999999999999991611392
)");
});

CB_TEST("c_library.printf_and_scanf_as_c_says", [] {
    if (!own_tools::available() || !sys::kWindows) return;
    CB_CHECK_EQ(output_of(program("print_exact"), "print_exact"), R"(exit 0
errors at once
0.00000 0.00|-0.000000 -0
0.1000000000000000055511151 99999999999999991611392
602 602
0 -1 0 -1 1 0 -1 0
0 1
1 1 1 1 2.5 1 1 75 1 1 333.33333333333331 1 1 9007199254740994 1 
)");
});

// Here it is on purpose not as with Microsoft's 2.0, which says that a file closed a second time was closed.
CB_TEST("c_library.a_file_closes_once", [] {
    if (!own_tools::available() || !sys::kWindows) return;
    CB_CHECK_EQ(output_of(program("close_twice"), "close_twice"), "exit 0\n 0 -1 9\n");
});
