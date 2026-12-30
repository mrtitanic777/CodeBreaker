// Libraries made of object files (build/own_compiler.hpp, library_c), and programs linked with them. What LIB says is what those of Visual C++ 2.0
// and 1.52c say.
#include <algorithm>
#include <filesystem>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

#include "build/front/archive.hpp"
#include "build/own_compiler.hpp"
#include "core/fs.hpp"
#include "core/testing.hpp"
#include "core/testing_work.hpp"

namespace {

using cb::build::tools::Bits;
using cb::build::tools::Run;
using Words = std::vector<std::string>;

struct Folder {
    Folder(std::string_view name, Bits kind) : path(cb::testing::work_path("front-librarian-test") / name), bits(kind) {
        std::error_code error;
        std::filesystem::remove_all(path, error);
        std::filesystem::create_directories(path);
    }
    // One object file of each: a.obj, b.obj ...
    void objects(const std::vector<std::string_view>& sources) const {
        Words all = {"/c", "/Zl", "/Gs"};
        for (std::size_t i = 0; i < sources.size(); ++i) {
            all.push_back(std::string(1, static_cast<char>('a' + i)) + ".c");
            cb::fs::write_text(path / all.back(), sources[i]);
        }
        CB_CHECK_EQ(cb::build::tools::compile_c(bits, all, path).exit_code, 0);
    }
    std::string lib(const Words& arguments, int exit_code = 0) const {
        const Run run = cb::build::tools::library_c(bits, arguments, path);
        CB_CHECK_EQ(run.exit_code, exit_code);
        return run.out;
    }
    std::string link(const Words& arguments, int exit_code = 0) const {
        const Run run = cb::build::tools::link_c(bits, arguments, path);
        CB_CHECK_EQ(run.exit_code, exit_code);
        return run.out;
    }
    std::string read(const char* name) const { return cb::fs::read_text(path / name); }
    bool has(const char* name) const { return std::filesystem::exists(path / name); }

    std::filesystem::path path;
    Bits bits;
};

}  // namespace

CB_TEST("front_librarian.members_come_go_and_are_replaced", [] {
    const Folder f("members", Bits::ThirtyTwo);
    f.objects({"int one(void) { return 1; }\n", "int two(void) { return 2; }\n", "int one(void);\nint start(void) { return one(); }\n"});
    CB_CHECK_EQ(f.lib({"/nologo", "/OUT:t.lib", "a.obj", "b.obj"}), std::string());
    CB_CHECK_EQ(f.lib({"/list", "t.lib"}), std::string("a.obj\nb.obj\n"));
    CB_CHECK_EQ(f.lib({"t.lib", "b.obj"}), std::string("Replacing b.obj\n"));
    CB_CHECK_EQ(f.lib({"/list", "t.lib"}), std::string("b.obj\na.obj\n"));
    CB_CHECK_EQ(f.link({"/entry:start", "/subsystem:console", "/out:t.exe", "c.obj", "t.lib"}), std::string());
    CB_CHECK_EQ(f.lib({"/extract:a.obj", "/out:again.obj", "t.lib"}), std::string());
    CB_CHECK_EQ(f.read("again.obj"), f.read("a.obj"));
    CB_CHECK_EQ(f.lib({"/remove:A.OBJ", "t.lib"}), std::string());
    CB_CHECK_EQ(f.lib({"/remove:a.obj", "t.lib"}), std::string("LIB : warning LNK4014: cannot find member object a.obj\n"));
    CB_CHECK(f.link({"/entry:start", "/subsystem:console", "/out:t.exe", "c.obj", "t.lib"}, 24).find("unresolved external symbol \"_one\"") != std::string::npos);
    cb::fs::write_text(f.path / "all.rsp", "/out:two.lib\r\na.obj\r\nt.lib\r\n");
    CB_CHECK_EQ(f.lib({"@all.rsp"}), std::string());
    CB_CHECK_EQ(f.lib({"/list", "two.lib"}), std::string("a.obj\nb.obj\n"));
});

// A weak external (as in OLDNAMES.LIB) gives its name to those who look in the library: the member is taken, and with it the other name.
CB_TEST("front_librarian.a_second_name_is_found", [] {
    const Folder f("second-name", Bits::ThirtyTwo);
    f.objects({"int _one = 5;\n", "extern int one;\nint start(void) { return one; }\n"});
    // _one, which is __one if nothing else has it
    const std::string symbols = std::string("_one\0\0\0\0\0\0\0\0\0\0\0\0", 16) + "i\x01" + std::string("\2\0\0\0\3\0\0\0\0\0\0\0\0\0\0\0\0\0", 18) +
                                std::string("__one\0\0\0\0\0\0\0\0\0\0\0", 16) + std::string("\2\0", 2);
    cb::fs::write_text(f.path / "second.obj", std::string("\x4c\1\0\0\0\0\0\0\x14\0\0\0\3\0\0\0\0\0\0\0", 20) + symbols + std::string("\4\0\0\0", 4));
    CB_CHECK_EQ(f.lib({"/out:t.lib", "a.obj", "second.obj"}), std::string());
    CB_CHECK_EQ(f.link({"/entry:start", "/subsystem:console", "/out:t.exe", "b.obj", "t.lib"}), std::string());
});

CB_TEST("front_librarian.what_is_wrong_is_said_as_LIB_says_it", [] {
    const Folder f("wrong", Bits::ThirtyTwo);
    f.objects({"int one(void) { return 1; }\nint many;\n", "int one(void) { return 2; }\nint many;\n"});
    CB_CHECK_EQ(f.lib({"none.obj"}, 9), std::string("LIB : error LNK1104: cannot open file \"none.obj\"\n"));
    CB_CHECK_EQ(f.lib({"/out:t.lib", "a.c"}, 34), std::string("a.c : error LNK1136: invalid or corrupt file\n"));
    CB_CHECK_EQ(f.lib({"/list:x", "a.obj"}, 21), std::string("LIB : error LNK1117: syntax error in option \"list:x\"\n"));
    CB_CHECK_EQ(f.lib({"/foo", "/out:t.lib", "a.obj", "a.obj"}), std::string("LIB : warning LNK4044: unrecognized option \"foo\"; ignored\na.obj : warning LNK4042: object specified more than once; extras ignored\n"));
    CB_CHECK_EQ(f.lib({"/out:t.lib", "a.obj", "b.obj"}), std::string("b.obj : warning LNK4006: _one already defined in a.obj; second definition ignored\n"));
});

// ---- the library of a DLL

// What the texts say is what LIB 2.50 says; the two files have been compared with its, member by member.
CB_TEST("front_librarian.the_library_of_a_dll", [] {
    const Folder f("dll", Bits::ThirtyTwo);
    f.objects({"int __stdcall add(int a, int b) { return a + b; }\nint next(int a) { return a + 1; }\nint value = 7;\n__declspec(dllexport) int marked(void) { return 9; }\n",
               "int __stdcall add(int, int);\nint other(int);\nextern __declspec(dllimport) int value;\nint marked(void);\nint start(void) { return add(1, 2) + other(3) + value + marked(); }\n"});
    cb::fs::write_text(f.path / "a.def", "LIBRARY SHAPES\nEXPORTS\n  add @3\n  other=next @7 NONAME\n  value DATA\n  hidden=next PRIVATE\n");
    CB_CHECK_EQ(f.lib({"/def:a.def", "a.obj"}), std::string("   Creating library a.lib and object a.exp ...\n"));
    const std::string library = f.read("a.lib"), for_dll = f.read("a.exp");
    for (const char* name : {"SHAPES_IMPORT_DESCRIPTOR", "__imp__add@8", "_other", "__imp__value", "_marked"}) CB_CHECK(library.find(name) != std::string::npos);
    CB_CHECK(library.find("hidden") == std::string::npos && for_dll.find("hidden") != std::string::npos);
    CB_CHECK(for_dll.find(" -DLL -OUT:SHAPES.dll") != std::string::npos);
    CB_CHECK_EQ(f.link({"/entry:start", "/subsystem:console", "b.obj", "a.lib"}), std::string());
    const std::string program = f.read("b.exe");
    CB_CHECK(program.find("SHAPES.dll") != std::string::npos && program.find("marked") != std::string::npos);
    CB_CHECK(program.find("other") == std::string::npos);       // (asked for by its number)
});

CB_TEST("front_librarian.a_definition_file_alone_is_of_functions_of_c", [] {
    const Folder f("def", Bits::ThirtyTwo);
    cb::fs::write_text(f.path / "a.def", "; for LIB alone\nEXPORTS\n  one\n  two = OTHER.two\n  @three@4\n");
    CB_CHECK_EQ(f.lib({"/def:a.def", "/machine:ix86", "/name:zz.drv", "/out:z.lib"}), std::string("   Creating library z.lib and object z.exp ...\n"));
    const std::string library = f.read("z.lib"), for_dll = f.read("z.exp");
    CB_CHECK(library.find("zz.drv") != std::string::npos && library.find("__imp__two") != std::string::npos && library.find("__imp_@three@4") != std::string::npos);
    CB_CHECK(for_dll.find("OTHER.two") != std::string::npos && for_dll.find("-DLL") == std::string::npos);
});

CB_TEST("front_librarian.what_is_wrong_with_a_dll", [] {
    const Folder f("dll-faults", Bits::ThirtyTwo);
    f.objects({"int next(int a) { return a + 1; }\n"});
    const auto said = [&](std::string_view definitions, int exit_code) {
        cb::fs::write_text(f.path / "x.def", definitions);
        const std::string out = f.lib({"/def:x.def", "a.obj"}, exit_code);
        CB_CHECK(!f.has("x.lib") && !f.has("x.exp"));
        return out;
    };
    CB_CHECK_EQ(said("LIBRARY S\nEXPORTS\n nothere\n next\n", 24), std::string("LIB : error LNK2001: unresolved external symbol \"nothere\"\nx.lib : error LNK1120: 1 unresolved externals\n"));
    CB_CHECK_EQ(said("EXPORTS\n next @3\n b=next @3\n", 25), std::string("x.def : error LNK1121: duplicate ordinal number \"3\"\n"));
    CB_CHECK_EQ(said("EXPORTS\n next @0\n", 23), std::string("x.def : error LNK1119: invalid ordinal number \"0\"\n"));
    CB_CHECK_EQ(said("EXPORTS\n next NONAME\n", 26), std::string("x.def : error LNK1122: invalid keyword \"NONAME\"\n"));
    CB_CHECK_EQ(f.lib({"/def:none.def", "a.obj"}, 9), std::string("LIB : error LNK1104: cannot open file \"none.def\"\n"));
    CB_CHECK_EQ(f.lib({"/def:", "/machine:ix86"}, 54), std::string("LIB : error LNK1159: no output file specified\n"));
    CB_CHECK_EQ(f.lib({"/def:", "/include:_gone", "a.obj"}, 24), std::string("LIB : error LNK2001: unresolved external symbol \"_gone\"\na.lib : error LNK1120: 1 unresolved externals\n"));
});

// ---- IMPLIB

CB_TEST("front_librarian.the_import_library_of_16_bits", [] {
    const Folder f("implib", Bits::Sixteen);
    const auto implib = [&](const Words& arguments, int exit_code = 0) {
        const Run run = cb::build::tools::import_library_c(arguments, f.path);
        CB_CHECK_EQ(run.exit_code, exit_code);
        return run.out;
    };
    cb::fs::write_text(f.path / "x.def", "LIBRARY MYDLL\nDESCRIPTION 'a few'\nEXPORTS\n  WEP @1 RESIDENTNAME\n  _one @3\n  _two=_deux ; by its name\n");
    CB_CHECK_EQ(implib({"/nologo", "x.lib", "x.def"}), std::string());
    // (the bytes of IMPLIB 1.50)
    const auto module = [](std::string_view begin, std::string_view comment, std::size_t zeros) { return std::string(begin) + std::string(comment) + "\x8A\x02" + std::string(zeros, '\0'); };
    using namespace std::string_view_literals;
    CB_CHECK_EQ(f.read("x.lib").substr(16, 0x60), module("\x80\x05\0\x03WEP\0"sv, "\x88\x11\0\0\xA0\x01\x01\x03WEP\x05MYDLL\x01\0\0"sv, 18) + module("\x80\x06\0\x04_one\0"sv, "\x88\x12\0\0\xA0\x01\x01\x04_one\x05MYDLL\x03\0\0"sv, 16));
    CB_CHECK_EQ(implib({"/nowep", "/noi", "y.lib", "x.def"}), std::string());
    CB_CHECK(f.read("y.lib").find("WEP") == std::string::npos);
    f.objects({"int one(void);\nint two(void);\nint start(void) { return one() + two(); }\n"});
    CB_CHECK_EQ(f.link({"/NOE a,a.exe,nul,x.lib;"}, 2).find("unresolved"), std::string::npos);

    CB_CHECK_EQ(implib({"z.lib", "none.def"}, 1), std::string("IMPLIB : fatal error IM1604: none.def : cannot open file - No such file or directory\n"));
    CB_CHECK_EQ(implib({"z.lib"}, 1), std::string("IMPLIB : fatal error IM1608: no .DLL or .DEF file specified\n"));
    cb::fs::write_text(f.path / "bad.def", "LIBRARY A\nEXPORTS\n f @x\n");
    CB_CHECK_EQ(implib({"z.lib", "bad.def"}, 1), std::string("bad.def(3) : fatal error IM1602: syntax error in module-definition file\n"));
    CB_CHECK(!f.has("z.lib"));
    cb::fs::write_text(f.path / "twice.def", "LIBRARY A\nEXPORTS\n f\n F\n");
    CB_CHECK_EQ(implib({"z.lib", "twice.def"}, 1), std::string("IMPLIB : error IM2601: F multiply defined\n"));
    CB_CHECK_EQ(implib({"/noi", "z.lib", "twice.def"}), std::string());
});

// The names that stay in memory are asked for by name, the others by number; a DLL's own name and description are no exports.
CB_TEST("front_librarian.the_import_library_from_a_dll", [] {
    const Folder f("implib-dll", Bits::Sixteen);
    std::string dll(0x100, '\0');
    const auto put = [&](std::size_t at, std::string_view bytes) { dll.replace(at, bytes.size(), bytes); };
    put(0, "MZ");
    put(0x3C, "\x40");
    put(0x40, "NE");
    put(0x60, "\x10");                                 // the size of the names that do not stay
    put(0x66, "\x40");                                 // where those are that stay
    put(0x6C, "\xA0");
    put(0x80, std::string_view("\4MYLI\0\0\3ONE\1\0\0", 14));
    put(0xA0, std::string_view("\4text\0\0\3TWO\2\0\0", 14));
    cb::fs::write_text(f.path / "my.dll", dll);
    CB_CHECK_EQ(cb::build::tools::import_library_c({"my.lib", "my.dll"}, f.path).exit_code, 0);
    const std::string made = f.read("my.lib");
    CB_CHECK(made.find(std::string_view("\1\0\3ONE\4MYLI\3ONE", 14)) != std::string::npos);
    CB_CHECK(made.find(std::string_view("\1\1\3TWO\4MYLI\2\0", 13)) != std::string::npos);
    CB_CHECK(made.find("text") == std::string::npos);
    cb::fs::write_text(f.path / "no.dll", "MZ");
    CB_CHECK_EQ(cb::build::tools::import_library_c({"no.lib", "no.dll"}, f.path).out, std::string("IMPLIB : error IM2603: no.dll : invalid .DLL file\n"));
});

CB_TEST("front_librarian.names_that_are_long", [] {
    using cb::build::front::ArchiveMember;
    const std::vector<ArchiveMember> members = {{"a_name_of_many_letters.obj", {1, 2, 3}, {"_a"}}, {"short.obj", {4}, {}}, {"a_name_of_many_letters.obj", {5, 6}, {"_b"}}, {"another_name_of_many.obj", {}, {}}};
    const std::vector<std::uint8_t> made = cb::build::front::make_archive(members);
    const std::string text(made.begin(), made.end());
    const auto read = cb::build::front::read_archive(text);
    CB_CHECK(read.has_value());
    CB_CHECK(std::ranges::equal(*read, members, [](const ArchiveMember& a, const ArchiveMember& b) { return a.name == b.name && a.bytes == b.bytes; }));
    CB_CHECK(!cb::build::front::read_archive("no library").has_value());
    CB_CHECK(!cb::build::front::read_archive(std::string_view(text).substr(0, text.size() - 61)).has_value());
});

CB_TEST("front_librarian.the_commands_of_16_bits", [] {
    const Folder f("commands-16", Bits::Sixteen);
    f.objects({"int one(void) { return 1; }\nint many;\n", "int two(void) { return 2; }\nint first = 1;\n", "int one(void);\nint two(void);\nint start(void) { return one() + two(); }\n", "int one(void) { return 3; }\n"});
    CB_CHECK_EQ(f.lib({"/NOLOGO", "t", "+a+b.obj,t.lst;"}), std::string());
    CB_CHECK_EQ(f.read("t.lst"), std::string("_first............b\r\n_one..............a\r\n_two..............b\r\n\r\n\r\na\r\n  _one\r\n\r\nb\r\n  _first\r\n  _two\r\n"));
    CB_CHECK_EQ(f.lib({"t.lib +a;"}), std::string("LIB : warning U4150: a : module redefinition ignored\n"));
    CB_CHECK_EQ(f.lib({"t.lib -+a;"}), std::string());
    CB_CHECK(f.has("t.bak"));
    CB_CHECK_EQ(f.lib({"t.lib +d;"}), std::string("d.obj : warning U4151: '_one' : symbol defined in module a, redefinition ignored\n"));
    CB_CHECK_EQ(f.lib({"t.lib *b;"}), std::string("t.lib(d) : warning U4151: '_one' : symbol defined in module a, redefinition ignored\n"));
    CB_CHECK_EQ(f.lib({"t.lib -zz;"}, 2), std::string("LIB : error U2155: zz : module not in library; ignored\n"));
    CB_CHECK_EQ(f.lib({"t.lib +none;"}, 2), std::string("LIB : error U2157: none.obj : cannot access file\n"));
    CB_CHECK_EQ(f.lib({"/QQ", "t.lib;"}, 2), std::string("LIB : fatal error U1154: unrecognized option\n"));
    // (as makefiles write it: a line for each question of LIB, the second whether to make the library)
    cb::fs::write_text(f.path / "new.rsp", "new.lib\r\ny\r\n+a.obj &\r\n+b.obj\r\n\r\n");
    CB_CHECK_EQ(f.lib({"@new.rsp"}), std::string());
    CB_CHECK_EQ(f.lib({"big.lib", "/PAGESIZE:512", "new.lib", ";"}), std::string());
    CB_CHECK_EQ(f.read("big.lib").substr(0, 3), std::string("\xF0\xFD\x01"));
    CB_CHECK_EQ(f.link({"/NOE c,c.exe,nul,big.lib;"}, 2).find("unresolved"), std::string::npos);      // (that a start is missing is all)
});

CB_TEST("front_librarian.a_dictionary_of_many_names", [] {
    const Folder f("many", Bits::Sixteen);
    std::string all, user = "int start(void) { return 0";
    for (int i = 0; i < 700; ++i) {
        const std::string name = "f" + std::string(static_cast<std::size_t>(i % 23), 'x') + std::to_string(i);
        all += "int " + name + "(void) { return " + std::to_string(i) + "; }\n";
        user += " + " + name + "()";
    }
    f.objects({all, user + "; }\n"});
    CB_CHECK_EQ(f.lib({"t.lib a;"}), std::string());
    CB_CHECK_EQ(f.link({"b,b.exe,nul,t.lib;"}, 2).find("unresolved"), std::string::npos);
});

// A DOS program stays one when a library has an exported function that nothing uses.
CB_TEST("front_librarian.an_export_that_is_not_used_makes_no_program_for_windows", [] {
    const Folder f("exported", Bits::Sixteen);
    f.objects({"int _export one(void) { return 1; }\n", "int two(void) { return 2; }\n", "int two(void);\nint start(void) { return two(); }\n"});
    CB_CHECK_EQ(f.lib({"t.lib a b;"}), std::string());
    const std::string said = f.link({"c,c.exe,c.map,t.lib;"}, 2);
    CB_CHECK(said.ends_with("LINK : fatal error L4038: program has no starting address\n") && said.find("unresolved") == std::string::npos);
    CB_CHECK(f.read("c.map").find("Windows") == std::string::npos);
});
