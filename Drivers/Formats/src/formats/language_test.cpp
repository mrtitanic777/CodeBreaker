// Tests of formats/language.hpp: the table's text, the symbol classifier, made-up files for each container, and real binaries
// built by each toolchain (testdata/language/: MSVC, clang-cl, MinGW, rustc, javac, the .NET compilers).
//
// Behaviour pinned here: a C++ program's C-runtime marks do not make it C (the C family is subsumed once C++ marks add up to 30); a program with no
// language mark of its own is "not established", never a guess; a managed assembly with no other language's marks is C#; a class file is
// Java unless Kotlin's or Scala's annotations are in it.
#include "formats/language.hpp"

#include <chrono>
#include <iostream>

#include "core/error.hpp"
#include "core/env.hpp"
#include "core/fs.hpp"
#include "core/testing.hpp"

using namespace cb;
namespace lang = cb::formats::language;

namespace {

std::filesystem::path data(const char* name) { return testing::data_path(std::string("formats/testdata/language/") + name); }

lang::Verdict of(const char* name) { return lang::detect(data(name)); }

std::string tool(const lang::Verdict& v) { return v.primary() ? v.primary()->language + "/" + v.primary()->toolchain : "none"; }

void put32(Bytes& b, std::size_t at, std::uint32_t v) {
    for (int k = 0; k < 4; ++k) b[at + static_cast<std::size_t>(k)] = static_cast<std::uint8_t>(v >> (8 * k));
}
void put16(Bytes& b, std::size_t at, std::uint32_t v) {
    b[at] = static_cast<std::uint8_t>(v);
    b[at + 1] = static_cast<std::uint8_t>(v >> 8);
}
void put_text(Bytes& b, std::size_t at, std::string_view s) { std::copy(s.begin(), s.end(), b.begin() + static_cast<std::ptrdiff_t>(at)); }

// A made-up PE32: one section ".text" (named `section`), importing `dlls`, with `blob` as the section's bytes.
Bytes made_pe(const std::vector<std::string>& dlls, std::string_view blob, std::string_view section = ".text") {
    Bytes b(0x1000 + blob.size() + 0x400, 0);
    b[0] = 'M';
    b[1] = 'Z';
    put32(b, 0x3C, 0x80);
    put_text(b, 0x80, std::string_view("PE\0\0", 4));
    put16(b, 0x84, 0x14C);
    put16(b, 0x86, 1);        // sections
    put16(b, 0x94, 0xE0);     // optional header size
    put16(b, 0x98, 0x10B);    // PE32
    put32(b, 0x98 + 92, 16);  // data directories
    const std::size_t sec = 0x98 + 0xE0;
    put_text(b, sec, section);
    put32(b, sec + 8, 0x2000);       // virtual size
    put32(b, sec + 12, 0x1000);      // rva
    put32(b, sec + 16, 0x2000);      // raw size
    put32(b, sec + 20, 0x400);       // raw pointer
    // import directory at rva 0x1100 (file 0x500): descriptors, then the names
    put32(b, 0x98 + 96 + 8, 0x1100);
    put32(b, 0x98 + 96 + 12, static_cast<std::uint32_t>(20 * (dlls.size() + 1)));
    std::size_t name_at = 0x500 + 20 * (dlls.size() + 1);
    for (std::size_t i = 0; i < dlls.size(); ++i) {
        put32(b, 0x500 + 20 * i + 12, static_cast<std::uint32_t>(name_at - 0x400 + 0x1000));
        put_text(b, name_at, dlls[i]);
        name_at += dlls[i].size() + 1;
    }
    put_text(b, 0x1000, blob);   // after the imports (file 0x1000 lies past the section's first 0xC00 bytes)
    return b;
}

}  // namespace

CB_TEST("formats.language.the_table_has_its_rules", [] {
    const lang::Table& t = lang::Table::standard();
    CB_CHECK(t.rules() > 150);
    CB_CHECK_EQ(t.display("cpp"), "C++");
    CB_CHECK_EQ(t.display("nothing-like-it"), "nothing-like-it");
    CB_CHECK_EQ(t.back_end("cpp", "msvc"), "cpp17");
    CB_CHECK_EQ(t.back_end("pascal", "delphi"), "pascal");
    CB_CHECK_EQ(t.back_end("vb6", "vb"), "vb6");
    CB_CHECK_EQ(t.back_end("fortran", "gfortran"), "fortran");
    CB_CHECK_EQ(t.back_end("nim", "nim"), "");
    CB_CHECK_EQ(t.back_end("objc", "clang"), "objc");
    CB_CHECK_EQ(t.back_end("swift", "swiftc"), "swift");
});

CB_TEST("formats.language.a_malformed_rule_names_its_line", [] {
    CB_CHECK_THROWS_AS(FormatError, lang::Table::parse("string | pe | cpp | msvc | 20 | 1 | ab | two bytes match everywhere"));
    CB_CHECK_THROWS_AS(FormatError, lang::Table::parse("# fine\nstring | nowhere | cpp | msvc | 20 | 1 | abcdef | no such container"));
    CB_CHECK_THROWS_AS(FormatError, lang::Table::parse("string | pe | cpp | msvc | 0 | 1 | abcdef | weight 0"));
    CB_CHECK_THROWS_AS(FormatError, lang::Table::parse("symbol | * | cpp | msvc | 0 | 1 | nope | a test needs ^ ~ or $"));
    CB_CHECK_THROWS_AS(FormatError, lang::Table::parse("what | is | this"));
    CB_CHECK_EQ(lang::Table::parse("# only a comment\n\n").rules(), std::size_t{0});
});

CB_TEST("formats.language.one_symbol_says_its_language", [] {
    struct Case {
        const char* name;
        const char* language;
    };
    const Case cases[] = {{"?area@Rect@@UEBAHXZ", "cpp"},
                          {"_ZN4core3fmt5write17h0123456789abcdefE", "rust"},
                          {"_ZN3foo3barEv", "cpp"},
                          {"_RNvCs1234_7mycrate4main", "rust"},
                          {"$s4main3fooyyF", "swift"},
                          {"-[NSObject init]", "objc"},
                          {"main.main", "go"},
                          {"net/http.(*Client).Do", "go"},
                          {"_D3std5stdio7writelnFAyaZv", "d"},
                          {"__mod_MOD_proc", "fortran"},
                          {"@Classes@TList@Add$qqrpv", "pascal"},
                          {"@Foo@bar$qv", "cpp"},
                          {"memcpy", ""},
                          {"", ""}};
    for (const Case& c : cases) CB_CHECK_EQ(lang::of_symbol(c.name).language, std::string(c.language));
    CB_CHECK_EQ(lang::of_symbol("_ZN3foo3barEv").language, "cpp");   // (not Rust: no hash)
});

CB_TEST("formats.language.a_made_up_pe_with_cpp_marks_is_cpp_and_not_c", [] {
    const Bytes pe = made_pe({"KERNEL32.dll", "MSVCP140.dll", "VCRUNTIME140.dll"}, "xx.?AVfoo@@ __CxxFrameHandler3 .?AVbar@@ yy");
    const lang::Verdict v = lang::detect(pe);
    CB_CHECK_EQ(v.container, "pe");
    CB_CHECK(v.primary() != nullptr);
    CB_CHECK_EQ(tool(v), "cpp/msvc");
    CB_CHECK(v.primary()->confidence >= 60);
    CB_CHECK(v.find("c") == nullptr);   // the C runtime's marks are the family's: C++ subsumes them
});

CB_TEST("formats.language.a_made_up_pe_with_only_the_c_runtime_is_c_and_hedged", [] {
    const lang::Verdict v = lang::detect(made_pe({"KERNEL32.dll", "VCRUNTIME140.dll", "api-ms-win-crt-stdio-l1-1-0.dll"}, "hello"));
    CB_CHECK_EQ(tool(v), "c/msvc");
    CB_CHECK(v.primary()->confidence < 60);
});

CB_TEST("formats.language.nothing_is_not_a_guess", [] {
    const lang::Verdict v = lang::detect(made_pe({"KERNEL32.dll"}, "plain bytes"));
    CB_CHECK(v.primary() == nullptr);
    CB_CHECK_EQ(v.summary(), "language not established");
    CB_CHECK(lang::detect(Bytes{}).primary() == nullptr);
    CB_CHECK(lang::detect(Bytes(100, 7)).primary() == nullptr);
});

CB_TEST("formats.language.vb6_by_its_runtime_dll_and_delphi_by_its_sections", [] {
    CB_CHECK_EQ(tool(lang::detect(made_pe({"MSVBVM60.DLL"}, "VB5! ThunRTMain"))), "vb6/vb");
    const Bytes delphi = made_pe({"kernel32.dll"}, "xx\x07TObject yy SOFTWARE\\Borland\\Delphi\\RTL", "CODE");
    CB_CHECK_EQ(tool(lang::detect(delphi)), "pascal/delphi");
});

CB_TEST("formats.language.go_by_its_build_info_and_function_table", [] {
    std::string blob = "xx\xff Go buildinf:\x08\x02 yy runtime.main zz";
    blob += std::string("\xf1\xff\xff\xff\x00\x00\x01\x08", 8);
    const lang::Verdict v = lang::detect(made_pe({"kernel32.dll"}, blob));
    CB_CHECK_EQ(tool(v), "go/gc");
    CB_CHECK(v.primary()->confidence >= 70);
});

CB_TEST("formats.language.a_class_file_is_java_with_its_version_and_kotlin_when_it_says_so", [] {
    Bytes cls(64, 0);
    cls[0] = 0xCA, cls[1] = 0xFE, cls[2] = 0xBA, cls[3] = 0xBE, cls[7] = 52;   // Java 8
    lang::Verdict v = lang::detect(cls);
    CB_CHECK_EQ(v.container, "class");
    CB_CHECK_EQ(tool(v), "java/javac");
    bool version = false;
    for (const std::string& e : v.primary()->evidence) version = version || e == "class file version 52.0 (Java 8)";
    CB_CHECK(version);
    Bytes kt = cls;
    const std::string mark = "Lkotlin/Metadata;";
    kt.insert(kt.end(), mark.begin(), mark.end());
    v = lang::detect(kt);
    CB_CHECK_EQ(tool(v), "kotlin/kotlinc");
    CB_CHECK(v.find("java") == nullptr);   // Kotlin subsumes Java
    // a universal Mach-O starts with the same four bytes: its architecture count is not a class file's version
    Bytes fat(64, 0);
    fat[0] = 0xCA, fat[1] = 0xFE, fat[2] = 0xBA, fat[3] = 0xBE, fat[7] = 2;
    CB_CHECK_EQ(lang::detect(fat).container, "macho");
});

CB_TEST("formats.language.the_xbox_consoles_are_cpp", [] {
    Bytes xex(64, 0);
    put_text(xex, 0, "XEX2");
    CB_CHECK_EQ(tool(lang::detect(xex)), "cpp/xdk");
    Bytes xbe(64, 0);
    put_text(xbe, 0, "XBEH");
    CB_CHECK_EQ(tool(lang::detect(xbe)), "cpp/xdk");
});

CB_TEST("formats.language.a_file_that_does_not_exist_is_an_empty_verdict_with_a_note", [] {
    const lang::Verdict v = lang::detect(data("no-such-file.exe"));
    CB_CHECK(v.primary() == nullptr);
    CB_CHECK(!v.note.empty());
});

CB_TEST("formats.language.the_back_end_is_said_plainly", [] {
    const lang::Table& t = lang::Table::standard();
    const lang::Verdict cpp = lang::detect(made_pe({"MSVCP140.dll"}, ".?AVa@@ .?AVb@@ __CxxFrameHandler3"));
    const auto none = [](std::string_view) { return false; };
    const auto all = [](std::string_view) { return true; };
    lang::BackEnd b = lang::back_end(cpp, t, none);
    CB_CHECK_EQ(b.language, "C++");
    CB_CHECK(b.target.empty());
    CB_CHECK(b.note.find("not wired yet") != std::string::npos);
    b = lang::back_end(cpp, t, all);
    CB_CHECK_EQ(b.target, "cpp17");
    const lang::Verdict delphi = lang::detect(made_pe({"kernel32.dll"}, "\x07TObject SOFTWARE\\Borland\\Delphi\\RTL", "CODE"));
    b = lang::back_end(delphi, t, all);
    CB_CHECK_EQ(b.target, "pascal");   // (once a path writes a native program as Pascal, a Delphi program reports it)
    b = lang::back_end(delphi, t, none);
    CB_CHECK(b.target.empty());
    CB_CHECK_EQ(b.language, "Pascal (Delphi / Free Pascal)");
    CB_CHECK(b.note.find("pascal back end for native programs is not wired yet") != std::string::npos);   // (Pascal is written from Java, C# and C: no path reads a native program yet)
    CB_CHECK(lang::back_end(lang::detect(made_pe({"msvcrt.dll"}, "NimMain")), t, all).note.find("no back end for that language yet") != std::string::npos);
    if (std::filesystem::exists(data("dotnet_vb.dll"))) {   // a VB.NET assembly names the vbnet back end
        b = lang::back_end(of("dotnet_vb.dll"), t, none);
        CB_CHECK_EQ(b.language, "VB.NET");
        CB_CHECK(b.target.empty());
        CB_CHECK(b.note.find("vbnet back end for native programs is not wired yet") != std::string::npos);
        CB_CHECK_EQ(lang::back_end(of("dotnet_vb.dll"), t, all).target, "vbnet");
    }
    if (std::filesystem::exists(data("dotnet_fs.dll"))) {   // an F# assembly names the fsharp back end
        b = lang::back_end(of("dotnet_fs.dll"), t, none);
        CB_CHECK_EQ(b.language, "F#");
        CB_CHECK(b.target.empty());
        CB_CHECK(b.note.find("fsharp back end for native programs is not wired yet") != std::string::npos);
        CB_CHECK_EQ(lang::back_end(of("dotnet_fs.dll"), t, all).target, "fsharp");
    }
    CB_CHECK(lang::back_end(lang::Verdict{}, t, all).note.find("not established") != std::string::npos);
});

// ---- real binaries -----------------------------------------------------------------------------------------------------------------------

CB_TEST("formats.language.real_binaries_by_each_toolchain", [] {
    struct Case {
        const char* file;
        const char* expect;   // "<language>/<toolchain>"
    };
    const Case cases[] = {
        {"msvc_c_md.exe", "c/msvc"},       {"msvc_cpp_md.exe", "cpp/msvc"}, {"msvc_mixed.exe", "cpp/msvc"},   {"clangcl_cpp.exe", "cpp/msvc"},
        {"mingw_c.exe", "c/gcc"},          {"mingw_cpp.exe", "cpp/gcc"},    {"rust_hello.exe", "rust/rustc"}, {"Hello.class", "java/javac"},
        {"dotnet_cs.dll", "csharp/roslyn"}, {"dotnet_fs.dll", "fsharp/fsc"},  {"dotnet_vb.dll", "vbnet/roslyn"},
        {"msvc_c_mt.exe", "c/msvc"},       {"msvc2017_c.exe", "c/msvc"},    {"msvc2017_mixed.exe", "cpp/msvc"}, {"mingw_mixed.exe", "cpp/gcc"},
        {"msvc_cppcli.exe", "cppcli/msvc"},
    };
    for (const Case& c : cases) {
        if (!std::filesystem::exists(data(c.file))) continue;
        const lang::Verdict v = of(c.file);
        if (tool(v) != c.expect) std::cout << c.file << ": " << v.report();
        CB_CHECK_EQ(tool(v), std::string(c.expect));
    }
});

CB_TEST("formats.language.a_cpp_program_with_c_files_shows_both_and_a_cpp_one_alone_shows_only_cpp", [] {
    // the Rich header counts the objects each front end of Microsoft's compiler made: the C file of a mixed program is one of them
    for (const char* file : {"msvc_mixed.exe", "msvc2017_mixed.exe"}) {
        const lang::Verdict v = of(file);
        CB_CHECK_EQ(tool(v), "cpp/msvc");
        CB_CHECK(v.find("c") != nullptr);
    }
    CB_CHECK(of("msvc_cpp_md.exe").find("c") == nullptr);
    CB_CHECK(of("msvc_c_md.exe").find("cpp") == nullptr);
    // a static C program carries the runtime's own run-time type information: it is not a C++ program for that
    CB_CHECK(of("msvc_c_mt.exe").find("cpp") == nullptr);
    // a MinGW program names its functions: the C++ ones and the runtime's C ones are told apart
    const lang::Verdict mingw = of("mingw_mixed.exe");
    bool cpp_names = false, c_names = false;
    for (const lang::Part& p : mingw.parts) {
        cpp_names = cpp_names || (p.language == "cpp" && p.functions >= 5);
        c_names = c_names || (p.language == "c" && p.functions >= 5);
    }
    CB_CHECK(cpp_names && c_names);
});

// CB_LANGDETECT_DIR=<folder>: print the verdict on every file under it (how the table of the report is made; CB_LANGDETECT_BRIEF=1: one line
// a file); nothing is checked.
CB_TEST("formats.language.report_a_folder", [] {
    const std::optional<std::string> dir = testing::opt_in("CB_LANGDETECT_DIR", "a folder to print language verdicts for");
    const bool brief = env::flag("CB_LANGDETECT_BRIEF");
    std::error_code ec;
    for (std::filesystem::recursive_directory_iterator it(fs::from_text(*dir), std::filesystem::directory_options::skip_permission_denied, ec), end; !ec && it != end; it.increment(ec)) {
        if (!it->is_regular_file(ec) || it->file_size(ec) < 512) continue;
        const auto t0 = std::chrono::steady_clock::now();
        const lang::Verdict v = lang::detect(it->path());
        const auto us = std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - t0).count();
        if (brief) {
            if (v.container.empty() || v.container == "unknown") continue;
            std::cout << fs::to_text(it->path()) << " | " << v.container << " | " << v.summary() << " | " << us << " us | " << it->file_size(ec) << " bytes\n";
        } else {
            std::cout << "== " << fs::to_text(it->path().filename()) << "\n" << v.report();
        }
    }
});
