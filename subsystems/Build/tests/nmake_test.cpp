// Makefiles as Microsoft's NMAKE 1.50 works through them: what it says and runs for each of these was compared with it.
#include "build/nmake.hpp"

#include <algorithm>
#include <chrono>
#include <chrono>
#include <filesystem>
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "build/own_tools.hpp"
#include "core/fs.hpp"
#include "core/testing.hpp"
#include "core/testing_work.hpp"

using namespace cb;
namespace nmake = cb::build::nmake;

namespace {

struct Done {
    std::string out, err;
    int code = 0;
};

class Folder {
public:
    explicit Folder(std::string_view name) : path_(testing::work_path("nmake-test") / name) {
        std::error_code error;
        std::filesystem::remove_all(path_, error);
        std::filesystem::create_directories(path_);
    }
    // (as when one file more is put into it)
    void make_newer(const std::string& folder) const { fs::set_last_write_time(path_ / folder, std::filesystem::file_time_type::clock::now() + std::chrono::hours(2)); }
    // `age` in hours.
    void file(const std::string& name, const std::string& text = "", int age = 0) const {
        std::filesystem::create_directories((path_ / name).parent_path());
        fs::write_text(path_ / name, text);
        std::filesystem::last_write_time(path_ / name, std::filesystem::file_time_type::clock::now() - std::chrono::hours(age));
    }
    bool has(const std::string& name) const { return std::filesystem::exists(path_ / name); }
    std::string text(const std::string& name) const { return fs::read_text(path_ / name); }

    Done run(const std::string& makefile, std::vector<std::string> arguments = {}, std::map<std::string, std::string> variables = {}) const {
        file("a.mak", makefile);
        arguments.insert(arguments.begin(), {"/nologo", "/f", "a.mak"});
        Done d;
        nmake::Surroundings s;
        s.folder = path_;
        s.variable = [&](std::string_view name) -> std::optional<std::string> {
            const auto it = variables.find(std::string(name));
            return it != variables.end() ? std::optional(it->second) : name == "COMSPEC" || name == "TMP" ? nmake::Surroundings::of_this_process().variable(name) : std::nullopt;
        };
        s.out = [&](std::string_view t) { d.out += t; };
        s.err = [&](std::string_view t) { d.err += t; };
        d.code = nmake::run(arguments, s);
        std::erase(d.out, '\r');
        return d;
    }
    // What it would run.
    std::string shown(const std::string& makefile, std::vector<std::string> arguments = {}, std::map<std::string, std::string> variables = {}) const {
        arguments.insert(arguments.begin(), "/n");
        const Done d = run(makefile, std::move(arguments), std::move(variables));
        return d.out + d.err;
    }

private:
    std::filesystem::path path_;
};

}  // namespace

CB_TEST("nmake.macros", [] {
    const Folder f("macros");
    const std::string text = "A = one two   # a remark\nB=$(A) x\nC = a.c dir\\b.c c.obj\nA = changed\nD = $(C:.c=.obj)\nF = $(NONE)$(FROMENV)\nG = $$\nH = a^#b\nI = a \\\n    b\nY=$(Z)\nZ=later\n"
                             "all:\n\techo $(A)!$(B)!$(D)!$(C:c=z)!$(F)!$G!$(H)!$(I)!$(Y)\n";
    CB_CHECK_EQ(f.shown(text, {}, {{"FROMENV", "env$$x"}}), "\techo changed!changed x!a.obj dir\\b.obj c.obj!a.z dir\\b.z z.obj!env$x!$!a#b!a  b!later\n");
    // The macros in a command are the ones of the place where it stands.
    CB_CHECK_EQ(f.shown("A=1\nall : two\n\techo $(A) $(B)\nB=late\nA=2\ntwo :\n\techo $(A) $(B) $(@F)\nB=later\n"), "\techo 2 late two\n\techo 1 \n");
    // The command line goes before the makefile, that before the environment; with /E the environment before the makefile.
    const std::string order = "X=file\nY=file\nall:\n\techo $(X) $(Y)\n";
    CB_CHECK_EQ(f.shown(order, {"X=line"}, {{"Y", "variable"}}), "\techo line file\n");
    CB_CHECK_EQ(f.shown(order, {"/e"}, {{"Y", "variable"}}), "\techo file variable\n");
    CB_CHECK_EQ(f.shown("A=$(A)2\nA=$(A)3\nall:\n\techo $(A)\n"), "\techo 23\n");
    // "^" in front of "$" is left to the shell.
    CB_CHECK_EQ(f.shown("A=a^$x\nall:\n\techo $(A) ^$(B) ^^\n"), "\techo a^$x ^$(B) ^^\n");
});

CB_TEST("nmake.the_macros_of_a_target", [] {
    const Folder f("targets");
    f.file("dir/q.c");
    f.file("p1.c");
    f.file("p2.c");
    CB_CHECK_EQ(f.shown("dir\\t3.x : dir\\q.c\n\techo $@ $* $** $? [$(@D)] [$(@B)] [$(@F)] [$(@R)] [$(**D)] [$(**F)] [$(*F)]\n"),
                "\techo dir\\t3.x dir\\t3 dir\\q.c dir\\q.c [dir] [t3] [t3.x] [dir\\t3] [dir] [q.c] [t3]\n");
    CB_CHECK_EQ(f.shown("all : p1.c p2.c\n\techo $(**:.c=.obj) $(**D)\n\t!echo $(@)-$(**F)\n\techo %s 100%% %|fF.x\n"),
                "\techo p1.obj p2.obj . .\n\techo all-p1.c\n\techo all-p2.c\n\techo p1.c 100% p1.x\n");
    CB_CHECK_EQ(f.shown("all : b.t c.t\nb.t c.t: $$(@B).q $$@.r\n\techo $@: $**\nb.q c.q b.t.r c.t.r:\n"), "\techo b.t: b.q b.t.r\n\techo c.t: c.q c.t.r\n");
    CB_CHECK_EQ(f.shown("all : p?.c {none;dir}q.c\n\techo $**\n"), "\techo p1.c p2.c dir\\q.c\n");
});

CB_TEST("nmake.what_is_old_is_made", [] {
    const Folder f("times");
    f.file("old.x", "", 9);
    f.file("same.x", "", 1);
    f.file("late.y", "", 5);
    f.file("early.y", "", 20);
    const std::string text = "all : old.x same.x miss.x\nold.x : late.y early.y\n\techo old $?\nsame.x : late.y\n\techo same\nmiss.x :\n\techo miss\n";
    CB_CHECK_EQ(f.shown(text), "\techo old late.y\n\techo miss\n");
    CB_CHECK_EQ(f.shown(text, {"/a"}), "\techo old late.y early.y\n\techo same\n\techo miss\n");
    CB_CHECK_EQ(f.shown(text, {"same.x"}), "'same.x' is up-to-date\n");
    CB_CHECK_EQ(f.run(text, {"/q"}).code, 255);
    CB_CHECK_EQ(f.run(text, {"/q", "same.x"}).code, 0);
    CB_CHECK_EQ(f.shown("x3 :: early.y\n\techo first $?\nx3 :: late.y\n\techo second $?\n"), "\techo first early.y\n\techo second late.y\n");
    // Asked for nothing: all targets of the first description.
    CB_CHECK_EQ(f.shown("a1 b1 : c1\n\techo $@\nc1 :\n\techo c1\nd1 :\n\techo d1\n"), "\techo c1\n\techo a1\n\techo b1\n");
    CB_CHECK_EQ(f.shown("aa : bb\nbb : aa\n"), "NMAKE : fatal error U1071: cycle in dependency tree for target 'aa'\nStop.\n");
    CB_CHECK_EQ(f.shown("all : nothing.x\n"), "NMAKE : fatal error U1073: don't know how to make 'nothing.x'\nStop.\n");
});

CB_TEST("nmake.rules_for_extensions", [] {
    const Folder f("rules");
    f.file("a.foo");
    f.file("b.c");
    f.file("dir/z.foo");
    const std::string head = ".SUFFIXES : .foo .bar\n";
    CB_CHECK_EQ(f.shown(head + ".foo.bar:\n\techo [$<] [$**] [$?] [$*] [$@]\nall : a.bar dir\\z.bar\na.bar : extra.h\nextra.h :\n"),
                "\techo [a.foo] [extra.h] [extra.h a.foo] [a] [a.bar]\n\techo [dir\\z.foo] [dir\\z.foo] [dir\\z.foo] [dir\\z] [dir\\z.bar]\n");
    CB_CHECK_EQ(f.shown(head + "{dir}.foo{out}.bar:\n\techo dirs $< $@\n{dir}.foo.bar:\n\techo here $< $@\n.foo{out}.bar:\n\techo to $< $@\nall : out\\z.bar z.bar out\\a.bar\n"),
                "\techo here dir\\z.foo out\\z.bar\n\techo here dir\\z.foo z.bar\n\techo to a.foo out\\a.bar\n");
    // Those that are always there; /R is without them.
    CB_CHECK_EQ(f.shown("CFLAGS=/O2\nb.exe : b.obj\n\tlink b.obj\nb.obj : b.c\n"), "\tcl /O2 /c b.c\n\tlink b.obj\n");
    CB_CHECK_EQ(f.run("all : b.obj\n", {"/r"}).code, 2);
});

CB_TEST("nmake.directives", [] {
    const Folder f("directives");
    f.file("p.x");
    f.file("in/one.inc", "ONE=1\n!INCLUDE two.inc\n");
    f.file("in/two.inc", "TWO=2\n");
    const auto says = [&](const std::string& condition) { return f.shown("!IF " + condition + "\n!MESSAGE yes\n!ELSE\n!MESSAGE no\n!ENDIF\nall:\n"); };
    CB_CHECK_EQ(says("1 + 2 == 3 && \"$(X)\" == \"\""), "yes\n");
    CB_CHECK_EQ(says("(7 % 4) * 2 - 1 == 5 && (1 << 3) == 8 && ~0 == -1 && (6 & 3) == 2 && (6 | 1) == 7 && (6 ^^ 3) == 5"), "yes\n");
    CB_CHECK_EQ(says("0x10 == 16 && 010 == 8"), "yes\n");
    CB_CHECK_EQ(says("\"a\" == \"A\""), "no\n");
    CB_CHECK_EQ(says("EXIST(p.x) && !EXIST(\"nofile\") && !EXIST(p*.x)"), "yes\n");
    CB_CHECK_EQ(says("DEFINED(CC) && !DEFINED(X)"), "yes\n");
    CB_CHECK_EQ(says("1/0"), "a.mak(1) : fatal error U1079: illegal expression : divide by zero\nStop.\n");
    CB_CHECK_EQ(says("\"a\" == 1"), "a.mak(1) : fatal error U1080: operator and/or operand usage illegal\nStop.\n");
    CB_CHECK_EQ(says("1 =="), "a.mak(1) : fatal error U1023: syntax error in expression\nStop.\n");
    CB_CHECK_EQ(says("[exit 5] == 5"), "yes\n");
    CB_CHECK_EQ(f.shown("A=1\n!IFDEF A\n!IFDEF B\n!MESSAGE no\n!ELSE IFDEF A\n!MESSAGE yes\n!ELSE\n!MESSAGE no\n!ENDIF\n!ELSE\n!IF nonsense (\n!ENDIF\n!ENDIF\n!UNDEF A\n!IFDEF A\n!MESSAGE still\n!ENDIF\nall:\n"), "yes\n");
    CB_CHECK_EQ(f.shown("!INCLUDE in\\one.inc\nall:\n\techo $(ONE) $(TWO)\n"), "\techo 1 2\n");
    CB_CHECK_EQ(f.shown("A=x \\\n!IF 1\n y\n!ENDIF\nall :\n\techo $(A) \\\n!IF 0\n\tno\n!ENDIF\n\tb\n"), "\techo x  y  b\n");
    CB_CHECK_EQ(f.shown("!FOO\nall:\n"), "a.mak(1) : fatal error U1017: unknown directive '!FOO'\nStop.\n");
    CB_CHECK_EQ(f.shown("all:\n!ERROR stop here\n"), "a.mak(2) : fatal error U1050: stop here\nStop.\n");
});

CB_TEST("nmake.what_is_written_wrong", [] {
    const Folder f("wrong");
    const auto number = [&](const std::string& text) {
        const Done d = f.run(text);
        const std::size_t at = d.err.find("fatal error ");
        return at == std::string::npos ? std::string() : d.err.substr(at + 12, 5);
    };
    CB_CHECK_EQ(number("what\n"), "U1035");
    CB_CHECK_EQ(number("what is this\n"), "U1034");
    CB_CHECK_EQ(number("\techo z\n"), "U1033");
    CB_CHECK_EQ(number("A B=1\n"), "U1036");
    CB_CHECK_EQ(number("A.B=1\n"), "U1001");
    CB_CHECK_EQ(number("all:\n\techo $(A\n"), "U1000");
    CB_CHECK_EQ(number("all:\n\techo $(A:a)\n"), "U1003");
    CB_CHECK_EQ(number("all:\n\techo $(A:=b)\n"), "U1005");
    CB_CHECK_EQ(number("all:\n\techo $()\n"), "U1004");
    CB_CHECK_EQ(number("all:\n\techo $(@X)\n"), "U1002");
    CB_CHECK_EQ(number("!INCLUDE\nall:\n"), "U1031");
    CB_CHECK_EQ(number("!CMDSWITCHES +Z\nall:\n"), "U1024");
    CB_CHECK_EQ(number("!IFDEF\n!ENDIF\nall:\n"), "U1018");
    CB_CHECK_EQ(number("!IF \"a\n!ENDIF\nall:\n"), "U1022");
    CB_CHECK_EQ(number(".a.b : c.d\n\techo\nall:\n"), "U1086");
    CB_CHECK_EQ(number("aa : bb\naa :: cc\nbb cc:\n"), "U1087");
    CB_CHECK_EQ(number("A=$(B)\nB=$(A)\nall:\n"), "U1070");
    CB_CHECK_EQ(number("A=$$(A)\nall:\n"), "");
    CB_CHECK_EQ(number("all: x::y\n"), "U1033");
    CB_CHECK_EQ(number("all:\n\techo <<\nabc\n"), "U1033");
    CB_CHECK_EQ(number("!IF 1\nall:\n"), "U1020");
    CB_CHECK_EQ(number("all:\n\techo <<\n<< KEEP\n"), "U1094");
    CB_CHECK_EQ(number("all:\n\x1a\nanything\n"), "");
    CB_CHECK_EQ(number("all:\n!ELSE\n"), "U1021");
    CB_CHECK_EQ(f.run("all:\n", {"/zz"}).err, "NMAKE : fatal error U1065: invalid option 'z'\nStop.\n");
});

CB_TEST("nmake.commands_run", [] {
    const Folder f("commands");
    const Done d = f.run("all :\n\techo one\n\t@echo two\n\t-exit 3\n\t-2 exit 2\n\techo three\n");
    CB_CHECK_EQ(d.out, "\techo one\none\ntwo\n\texit 3\n\texit 2\n\techo three\nthree\n");
    CB_CHECK_EQ(d.code, 0);
    CB_CHECK_EQ(f.run("all :\n\t-1 exit 2\n\techo no\n").code, 2);
    CB_CHECK_EQ(f.run("all :\n\texit 2\n\techo on\n", {"/i"}).code, 0);
    CB_CHECK_EQ(f.run("all :\n\t@cd nofolder\n").err, "NMAKE : fatal error U1077: 'cd' : return code '0x1'\nStop.\n");
    const Done goes_on = f.run("all : one two\none :\n\texit 4\ntwo :\n\techo two\n", {"/k"});
    CB_CHECK_EQ(goes_on.out, "\texit 4\n\techo two\ntwo\n");
    CB_CHECK_EQ(goes_on.err, "NMAKE : warning U4010: 'one' : build failed; /K specified, continuing ...\nNMAKE : warning U4011: 'all' : not all dependents available; target not built\n");
    CB_CHECK_EQ(goes_on.code, 1);
    // Files whose text stands in the makefile.
    f.run("all : x.out\nx.out:\n\t@echo <<x1.tmp <<x2.tmp\none $@\n  !IF as it is # too\n<<KEEP\ntwo $$\n<<\n");
    CB_CHECK_EQ(f.text("x1.tmp"), "one x.out\n  !IF as it is # too\n");
    CB_CHECK(!f.has("x2.tmp"));
    CB_CHECK_EQ(f.shown("all :\n\techo <<x3.tmp\n<<\n\techo <<x4.tmp\n<<KEEP\n"), "\techo x3.tmp\n\techo x4.tmp\n\tdel x3.tmp\n");
    f.run("all :\n\t@echo <<x5.tmp\n!IF 0\nno\n!ELSE\nyes\n!ENDIF\n<<KEEP\n");
    CB_CHECK_EQ(f.text("x5.tmp"), "yes\n");
    f.run("L=a b\nall :\n\t@echo <<x6.tmp\n$(L: = ^\n)c $(L:b=^)d)\n<<KEEP\n");
    CB_CHECK_EQ(f.text("x6.tmp"), "a \nbc a )d\n");
    // cd holds for the commands behind it, and a makefile may run another one.
    f.file("dir/b.mak", "all:\n\t@echo in $(MAKEFLAGS) $(V)\n");
    CB_CHECK_EQ(f.run("all :\n\tcd dir\n\t$(MAKE) /nologo /f b.mak V=2\n").out, "\tcd dir\n\tNMAKE /nologo /f b.mak V=2\nin L 2\n");
});

CB_TEST("nmake.a_program_with_our_own_tools", [] {
    if (!build::own_tools::available()) return;       // (the build tools are not in this system's kernel)
    const Folder f("program");
    f.file("a.c", "int twice(int);\nint start(void) { return twice(21); }\n", 1);   // (an hour old: a file's own time comes from a coarser clock)
    f.file("b.c", "int twice(int a) { return a * 2; }\n", 1);
    const std::string text = "OBJS = a.obj b.obj\nCFLAGS = /O2 /nologo\na.exe : $(OBJS)\n\tlink /nologo /subsystem:console /entry:start /nodefaultlib /out:$@ $**\n";
    const Done d = f.run(text);
    CB_CHECK_EQ(d.code, 0);
    CB_CHECK(f.has("a.exe"));
    CB_CHECK_EQ(f.run(text).out, "'a.exe' is up-to-date\n");
});

// As the makefiles of Visual C++ 2.0 ask for its browser's file: there is none, and only that step is done again.
CB_TEST("nmake.a_folder_is_as_old_as_it_was_made", [] {
    const Folder f("folder");
    f.file("d/first", "");
    f.make_newer("d");
    f.file("a", "", -1);   // (an hour newer than the folder was made: GCC's library gives a file its time in whole seconds)
    CB_CHECK_EQ(f.run("a : d\n\techo made\n").out, "'a' is up-to-date\n");
});

CB_TEST("nmake.a_browser_file_is_not_made", [] {
    if (!build::own_tools::available()) return;
    const Folder f("browser");
    f.file("a.c", "int start(void) { return 0; }\n", 1);   // (an hour old, as above)
    const std::string text = "all : a.exe a.bsc\na.obj a.sbr : a.c\n\tcl /nologo /c /FR a.c\na.exe : a.obj\n\tlink /nologo /subsystem:console /entry:start /nodefaultlib a.obj\n"
                             "a.bsc : a.sbr\n\tbscmake.exe @<<\n/nologo /oa.bsc a.sbr\n<<\n";
    const Done d = f.run(text);
    CB_CHECK_EQ(d.code, 0);
    CB_CHECK(f.has("a.exe") && f.has("a.sbr") && !f.has("a.bsc"));
    CB_CHECK_EQ(f.text("a.sbr"), "");
    const Done again = f.run(text);
    CB_CHECK_EQ(again.code, 0);
    CB_CHECK(again.out.starts_with("\tbscmake.exe @") && again.out.ends_with("\nBSCMAKE: no browser file is made, CodeBreaker has none\n"));
    CB_CHECK_EQ(std::ranges::count(again.out, '\t'), 1);
});
