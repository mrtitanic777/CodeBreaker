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

CB_TEST("front_librarian.what_is_wrong_is_said_as_LIB_says_it", [] {
    const Folder f("wrong", Bits::ThirtyTwo);
    f.objects({"int one(void) { return 1; }\nint many;\n", "int one(void) { return 2; }\nint many;\n"});
    CB_CHECK_EQ(f.lib({"none.obj"}, 9), std::string("LIB : error LNK1104: cannot open file \"none.obj\"\n"));
    CB_CHECK_EQ(f.lib({"/out:t.lib", "a.c"}, 34), std::string("a.c : error LNK1136: invalid or corrupt file\n"));
    CB_CHECK_EQ(f.lib({"/list:x", "a.obj"}, 21), std::string("LIB : error LNK1117: syntax error in option \"list:x\"\n"));
    CB_CHECK_EQ(f.lib({"/foo", "/out:t.lib", "a.obj", "a.obj"}), std::string("LIB : warning LNK4044: unrecognized option \"foo\"; ignored\na.obj : warning LNK4042: object specified more than once; extras ignored\n"));
    CB_CHECK_EQ(f.lib({"/out:t.lib", "a.obj", "b.obj"}), std::string("b.obj : warning LNK4006: _one already defined in a.obj; second definition ignored\n"));
    f.lib({"/def:a.def"}, 2);       // (not built in)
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
