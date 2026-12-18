// Tests of recompile/xenon. The module runs programs (clang-cl, the PowerPC binutils, vswhere), so the tests hand it stand-ins through
// Config::runner: they play those programs, log what they were asked to run and in what environment, and write the files they would
// write. What is checked is what the module does with them: the arguments and environment it passes, how it reads their output, and
// what it leaves on disk. (One test runs the real cmd.exe on a real batch file, the only program of the module that is always there.)
// The instruction tests are written by a stand-in translator here; the real one writes them in x360_real_test.

#include "recompile/xenon.hpp"

#include <chrono>
#include <format>
#include <fstream>

#include "core/error.hpp"
#include "core/fs.hpp"
#include "core/testing.hpp"
#include "core/text.hpp"
#include "core/tools.hpp"

using namespace cb;
using namespace cb::recompile;
using namespace cb::recompile::xenon;
using cb::process::ProcessResult;
using cb::process::ProcessSpec;
namespace stdfs = std::filesystem;

namespace {

bool has(std::string_view text, std::string_view needle) { return text.find(needle) != std::string_view::npos; }

std::string lower_stem(const std::string& program) {
    std::string stem = stdfs::path(program).stem().string();
    return text::lower(stem);
}

ProcessResult result(int code, std::string out = {}, std::string err = {}) {
    ProcessResult r;
    r.exit_code = static_cast<std::uint32_t>(code);
    r.out = to_bytes(out);
    r.err = to_bytes(err);
    return r;
}

std::string text_of(const std::string& path) { return fs::read_text(fs::from_text(path)); }

// The programs, in process. Each answers by the name of the program it is asked to run.
struct FakeTools {
    std::vector<std::string> log;      // one line per run: the program's name, its arguments joined by '|', what matters of the environment
    std::string vswhere_answer;        // what vswhere prints ('|' is a new line)
    bool cc_fail = false;              // clang-cl fails

    std::string joined() const { return text::join(log, "\n"); }
    void clear() { log.clear(); }

    ProcessResult operator()(const ProcessSpec& spec) {
        const std::string& program = spec.argv.at(0);
        const std::string name = lower_stem(program);
        const std::vector<std::string> a(spec.argv.begin() + 1, spec.argv.end());
        const std::string fakevar = spec.env.contains("FAKEVAR") ? spec.env.at("FAKEVAR") : "-";
        const std::string cwd_name = spec.cwd ? spec.cwd->filename().string() : "-";

        if (name == "cmd") return run_cmd(a);
        if (name == "vswhere") {
            log.push_back("vswhere " + text::join(a, "|"));
            return result(0, text::replace_all(vswhere_answer, "|", "\n"));
        }
        if (name == "clang-cl") {
            log.push_back("clang-cl " + text::join(a, "|") + " FAKEVAR=" + fakevar + " CWD=" + cwd_name);
            if (cc_fail) return result(2, "cc stdout\n", "cc stderr: error\n");
            int sources = 0;
            for (const std::string& s : a) {
                if (s.empty() || s[0] == '/' || s[0] == '-') continue;
                if (!stdfs::exists(s)) return result(3, "", "missing source " + s + "\n");
                ++sources;
            }
            return result(0, "compiled " + std::to_string(sources) + " sources\n");
        }
        if (name == "ppc_tests") {
            const stdfs::path m = *spec.cwd / "mismatch.txt";
            return result(0, stdfs::exists(m) ? fs::read_text(m) : std::string(), "ppc_tests stderr\n");
        }
        if (name == "powerpc-none-elf-as") {
            log.push_back("powerpc-none-elf-as " + text::join(a, "|"));
            const std::string text = text_of(a.back());
            std::string o;
            for (const std::string& s : a) {
                if (s.rfind("-o", 0) == 0) o = s.substr(2);
            }
            if (has(text, "BAD")) return result(1, "", "  Error: bad instruction in " + stdfs::path(a.back()).filename().string() + "  \n");
            fs::write_text(fs::from_text(o), text);
            return result(0);
        }
        if (name == "powerpc-none-elf-objcopy") {
            // -O binary -j .text <object> <out>: the code. What the fake assembler put in the object says which: a word the stand-in
            // translator declines (DECLINE), else li r3, 1; then blr
            log.push_back("powerpc-none-elf-objcopy " + text::join(a, "|"));
            const std::string object = text_of(a.at(a.size() - 2));
            const std::uint32_t first = has(object, "DECLINE") ? 0x7C0007ECu : 0x38600001u;
            Bytes code;
            for (const std::uint32_t w : {first, 0x4E800020u}) {
                for (int s = 24; s >= 0; s -= 8) code.push_back(static_cast<std::uint8_t>(w >> s));
            }
            fs::write_file(fs::from_text(a.back()), code);
            return result(0);
        }
        if (name == "powerpc-none-elf-objdump") {
            // the listing: each label of the source at the start of the code (the code is one function)
            std::string listing = "\nfile format elf32-powerpc\n\nDisassembly of section .text:\n\n";
            const std::string source = text_of(a.back());
            for (const std::string_view line : text::lines(source)) {
                if (line.ends_with(':')) listing += "00100000 <" + std::string(line.substr(0, line.size() - 1)) + ">:\n";
            }
            return result(0, listing);
        }
        return result(99, "", "fake: unknown program " + program + "\n");
    }

private:
    // cmd /d /c <the batch file the module wrote>: what it holds is `call "<vcvars64.bat>" >nul && set`
    ProcessResult run_cmd(const std::vector<std::string>& a) {
        log.push_back("cmd " + text::join(a, "|"));
        const std::string script = text_of(a.back());
        const auto first = script.find("call \"");
        if (first == std::string::npos) return result(9, "", "no call in the script\n");
        const auto close = script.find('"', first + 6);
        const std::string bat = text_of(script.substr(first + 6, close - first - 6));
        if (has(bat, "exit /b 1")) return result(1);
        std::string out = "Path=C:\\Windows\r\n=C:=C:\\hidden\r\n";
        for (const std::string_view line : text::lines(bat)) {
            if (line.starts_with("set ")) out += std::string(line.substr(4)) + "\r\n";
        }
        return result(0, out);
    }
};

// A scratch world: a checkout, a Visual Studio with a clang-cl and a vcvars64.bat, a folder of binutils, and the fake programs to run.
struct World {
    fs::ScopedTempDir dir{"cb-xenon"};
    stdfs::path root = dir.path() / "r";
    stdfs::path state = dir.path() / "state";
    stdfs::path vs = dir.path() / "vs 1";   // (a space in the path: the quoting is part of what is tested)
    stdfs::path binutils = dir.path() / "bu";
    FakeTools tools;

    World() {
        fs::write_text(vs / "VC" / "Tools" / "Llvm" / "x64" / "bin" / "clang-cl.exe", "");
        fs::write_text(vs / "VC" / "Auxiliary" / "Build" / "vcvars64.bat", "@echo off\r\nset FAKEVAR=fromvcvars\r\nset FAKEEQ=a=b=c\r\n");
        for (const char* tool : {"as", "objdump", "objcopy"}) fs::write_text(binutils / std::format("powerpc-none-elf-{}.exe", tool), "");
    }

    Config config() {
        Config c;
        c.checkout_root = root;
        c.state_dir = state;
        c.visual_studio = vs;
        c.ppc_binutils = binutils;
        c.runner = [this](const ProcessSpec& spec) { return tools(spec); };
        return c;
    }
};

// The stand-in translator: every word a comment, but 0x7C0007EC (dcbz128), which it declines; and its decoder: every word an
// instruction, blr ending the flow.
emit::Translator stand_in_translator() {
    return [](std::uint32_t, std::uint32_t word, std::uint32_t, const emit::Names&) -> std::optional<emit::Translated> {
        if (word == 0x7C0007ECu) return std::nullopt;
        return emit::Translated{std::format("\t// translated {:08X}\n", word)};
    };
}
driver::WordDecoder stand_in_decoder() {
    return [](std::uint32_t, std::uint32_t word) {
        emit::Word w;
        w.word = word;
        w.decoded = true;
        w.mnemonic = word == 0x4E800020u ? "blr" : "w";
        w.ends_flow = word == 0x4E800020u;
        return w;
    };
}

// a test as Xenia writes one: its label, its inputs, an instruction, its results
std::string test_source(std::string_view label, std::string_view instruction = "li r3, 1") {
    return std::format("# a test\n{}:\n  #_ REGISTER_IN r4 7\n  #_ REGISTER_IN v3 [00000001, 00000002, 00000003, 00000004]\n  {}\n  blr\n"
                       "  #_ REGISTER_OUT r3 1\n  #_ REGISTER_OUT cr 0\n  #_ REGISTER_OUT v3 [00000001, 00000002, 00000003, 00000004]\n",
                       label, instruction);
}

}  // namespace

CB_TEST("recompile.xenon.locations_come_from_the_checkout", [] {
    const Xenon x(Config{.checkout_root = "C:/co", .state_dir = "C:/co/state"});
    CB_CHECK_EQ(fs::to_text(x.tests_dir()), "C:/co/Subsystems/Recompile/src/recompile/ppc_tests");
    CB_CHECK_EQ(fs::to_text(x.context_header()), "C:/co/Subsystems/Xbox360/src/xbox360/runtime/ppc_shared/ppc_context.h");
    CB_CHECK_EQ(fs::to_text(x.simde_dir()), "C:/co/ThirdParty/Bundled/simde");
    CB_CHECK_EQ(fs::to_text(x.sla()), "C:/co/Subsystems/Decompiler/src/decompile/engine/languages/ppc_64_xenonexact_be.sla");
    CB_CHECK_EQ(skipped_instruction_tests().size(), 2u);
    CB_CHECK_EQ(skipped_instruction_tests()[0], "ppc_testing_native_thunks");
    CB_CHECK_EQ(skipped_instruction_tests()[1], "seq_jumptable_constants");
});

CB_TEST("recompile.xenon.visual_studio_by_setting_by_vswhere_or_not_at_all", [] {
    World w;
    // the setting wins
    CB_CHECK(Xenon(w.config()).visual_studio() == w.vs);
    // else the locator's (cb::tools::visual_studio: CB_VISUAL_STUDIO, then vswhere)
    Config c = w.config();
    c.visual_studio.reset();
    {
        const fs::ScopedEnv named("CB_VISUAL_STUDIO", fs::to_text(w.vs));
        CB_CHECK(Xenon(c).visual_studio() == w.vs);
    }
    if (const auto found = tools::visual_studio()) CB_CHECK(Xenon(c).visual_studio() == *found);
    else CB_CHECK_THROWS_AS(ToolError, (void)Xenon(c).visual_studio());
});

CB_TEST("recompile.xenon.clang_cl_of_the_install", [] {
    World w;
    CB_CHECK(Xenon(w.config()).clang_cl() == w.vs / "VC" / "Tools" / "Llvm" / "x64" / "bin" / "clang-cl.exe");
    stdfs::remove(w.vs / "VC" / "Tools" / "Llvm" / "x64" / "bin" / "clang-cl.exe");
    CB_CHECK_THROWS_AS(ToolError, (void)Xenon(w.config()).clang_cl());
});

CB_TEST("recompile.xenon.msvc_env_is_what_vcvars_sets_and_is_read_once", [] {
    World w;
    Xenon x(w.config());
    const Environment& env = x.msvc_env();
    CB_CHECK_EQ(env.at("FAKEVAR"), "fromvcvars");
    CB_CHECK_EQ(env.at("FAKEEQ"), "a=b=c");      // a value with '=' in it is kept whole
    CB_CHECK_EQ(env.at("Path"), "C:\\Windows");
    CB_CHECK(!env.contains(""));                 // (the hidden per-drive entries start with '=')
    // the batch file the module wrote puts the quoted path in a call and asks for the environment as UTF-8
    const std::string script = fs::read_text(w.state / "xenon" / "msvc_env.cmd");
    CB_CHECK(has(script, "chcp 65001 >nul"));
    CB_CHECK(has(script, "call \"" + (w.vs / "VC" / "Auxiliary" / "Build" / "vcvars64.bat").string() + "\" >nul && set"));
    // read once: the batch file may go and the answer is the same object, with no second run
    stdfs::remove(w.vs / "VC" / "Auxiliary" / "Build" / "vcvars64.bat");
    w.tools.clear();
    CB_CHECK(&x.msvc_env() == &env);
    CB_CHECK(w.tools.log.empty());
    // a vcvars that fails gives no environment: an error, not an empty environment
    World bad;
    fs::write_text(bad.vs / "VC" / "Auxiliary" / "Build" / "vcvars64.bat", "@echo off\r\nexit /b 1\r\n");
    Xenon y(bad.config());
    CB_CHECK_THROWS_AS(ToolError, (void)y.msvc_env());
});

CB_TEST("recompile.xenon.msvc_env_through_the_real_cmd", [] {
    CB_WINDOWS_ONLY("it runs the real cmd.exe and vcvars64.bat");
    // no stand-in: the real cmd.exe runs the real batch file (in a folder with a space) and its `set` is parsed
    World w;
    fs::write_text(w.vs / "VC" / "Auxiliary" / "Build" / "vcvars64.bat", "@echo off\r\nset CB_XENON_TEST=from the batch file\r\nset CB_XENON_EQ=a=b\r\n");
    Config c = w.config();
    c.runner = nullptr;
    Xenon x(c);
    const Environment& env = x.msvc_env();
    CB_CHECK_EQ(env.at("CB_XENON_TEST"), "from the batch file");
    CB_CHECK_EQ(env.at("CB_XENON_EQ"), "a=b");
    CB_CHECK(env.contains("PATH") || env.contains("Path"));    // the rest of the environment comes through
    CB_CHECK(env.contains("SystemRoot") || env.contains("SYSTEMROOT") || env.contains("windir"));
});

CB_TEST("recompile.xenon.sync_written_changes_only_what_changed", [] {
    fs::ScopedTempDir dir("cb-xenon-sync");
    const stdfs::path fresh = dir.path() / "fresh", out = dir.path() / "out" / "ppc";
    fs::write_text(fresh / "a.cpp", "// a 1\n");
    fs::write_text(fresh / "b.cpp", "// b 1\n");

    // the first sync writes both files, into a folder it makes
    SyncResult r = sync_written(fresh, out);
    CB_CHECK_EQ(r.generated, 2u);
    CB_CHECK_EQ(r.changed, 2u);
    CB_CHECK(r.stale.empty());
    CB_CHECK_EQ(fs::read_text(out / "a.cpp"), "// a 1\n");

    // the same output again: nothing changed, and the files keep their times
    cb::fs::set_last_write_time(out / "a.cpp", stdfs::file_time_type::clock::now() - std::chrono::hours(5));
    const auto before = cb::fs::last_write_time(out / "a.cpp");
    r = sync_written(fresh, out);
    CB_CHECK_EQ(r.generated, 2u);
    CB_CHECK_EQ(r.changed, 0u);
    CB_CHECK(cb::fs::last_write_time(out / "a.cpp") == before);

    // a file whose content changes (the same size: compared by content, not size)
    fs::write_text(fresh / "b.cpp", "// b 2\n");
    r = sync_written(fresh, out);
    CB_CHECK_EQ(r.changed, 1u);
    CB_CHECK_EQ(fs::read_text(out / "b.cpp"), "// b 2\n");

    // a run that makes fewer files removes the ones it no longer makes, sorted; a folder in the output is left
    fs::write_text(out / "zz_old.cpp", "x");
    fs::make_dirs(out / "sub");
    stdfs::remove(fresh / "b.cpp");
    r = sync_written(fresh, out);
    CB_CHECK_EQ(r.generated, 1u);
    CB_CHECK(r.stale == (std::vector<std::string>{"b.cpp", "sub", "zz_old.cpp"}));
    CB_CHECK(!stdfs::exists(out / "b.cpp") && !stdfs::exists(out / "zz_old.cpp"));
    CB_CHECK(stdfs::is_directory(out / "sub"));
});

CB_TEST("recompile.xenon.out_directory_path_of_a_configuration", [] {
    CB_CHECK_EQ(out_directory_path("out_directory_path = \"ppc\"\n").value_or("-"), "ppc");
    CB_CHECK_EQ(out_directory_path("[main]\nfile_path = \"a\"\nout_directory_path=\"x/y z\"\r\n").value_or("-"), "x/y z");
    CB_CHECK_EQ(out_directory_path("out_directory_path\t=\t\"t\"").value_or("-"), "t");
    CB_CHECK_EQ(out_directory_path("out_directory_path = \"first\"\nout_directory_path = \"second\"").value_or("-"), "first");
    CB_CHECK(!out_directory_path("").has_value());
    CB_CHECK(!out_directory_path("  out_directory_path = \"indented\"").has_value());   // only at the start of a line
    CB_CHECK(!out_directory_path("# out_directory_path = \"comment\"").has_value());
    CB_CHECK(!out_directory_path("out_directory_path = ppc").has_value());              // not quoted
    CB_CHECK(!out_directory_path("out_directory_path = \"open").has_value());
});

CB_TEST("recompile.xenon.instruction_tests_assemble_write_build_and_run", [] {
    World w;
    Xenon x(w.config());
    const stdfs::path tests = x.tests_dir();
    fs::write_text(tests / "basic" / "add.s", test_source("test_add_1"));
    fs::write_text(tests / "basic" / "sub.s", test_source("test_sub_1"));
    fs::write_text(tests / "basic" / "ppc_testing_native_thunks.s", "THUNKS\n");     // never run
    fs::write_text(tests / "vmx" / "v1.s", test_source("test_v1_1", "DECLINE"));    // the translator declines its instruction
    fs::write_text(tests / "vmx" / "notes.txt", "not a test");
    const stdfs::path work = w.dir.path() / "work 2";
    fs::write_text(work / "mismatch.txt", "test_add_1 ctx.r3.u64 EXPECTED 1 ACTUAL 2\ntest_sub_1 mismatch\n\n   \ntest_add_1 again\n");

    InstructionTestOptions opt;
    opt.work = work;
    opt.march = "skylake";
    const InstructionTestResult r = x.instruction_tests(stand_in_translator(), stand_in_decoder(), opt);
    CB_CHECK_EQ(r.tested, 2u);                                                       // add and sub; v1 is left out, the thunk test never ran
    CB_CHECK(r.skipped == std::vector<std::string>{"v1"});
    CB_CHECK(r.mismatches == (std::vector<std::string>{"test_add_1 ctx.r3.u64 EXPECTED 1 ACTUAL 2", "test_sub_1 mismatch", "test_add_1 again"}));
    CB_CHECK(r.failed == (std::vector<std::string>{"test_add_1", "test_sub_1"}));    // sorted, once each

    // what was written: each test's functions in its own file, and main.cpp that sets the inputs, calls the function, checks the results
    CB_CHECK(stdfs::exists(work / "bin" / "add.text"));
    const std::string add = fs::read_text(work / "out" / "add.cpp");
    CB_CHECK(has(add, "#include <ppc_context.h>"));
    CB_CHECK(has(add, "PPC_EXTERN_FUNC(add_0);"));
    CB_CHECK(has(add, "// translated 38600001"));
    CB_CHECK(!stdfs::exists(work / "out" / "v1.cpp"));
    const std::string main = fs::read_text(work / "out" / "main.cpp");
    CB_CHECK(has(main, "void test_add_1(uint8_t* base) {"));
    CB_CHECK(has(main, "\tctx.r4.u64 = 7;\n"));
    CB_CHECK(has(main, "\tctx.v3.u32[3] = 0x00000001;\n\tctx.v3.u32[2] = 0x00000002;\n"));   // the first word the most significant
    CB_CHECK(has(main, "\tadd_0(ctx, base);\n\tPPC_CHECK_VALUE_U(test_add_1, ctx.r3.u64, 1);\n"));
    CB_CHECK(has(main, "PPC_CHECK_VALUE_U(test_add_1, ctx.v3.u32[0], 0x00000004);"));
    CB_CHECK(!has(main, "ctx.cr"));                                                  // the condition register is not compared
    CB_CHECK(!has(main, "test_v1_1"));
    CB_CHECK(has(main, "\ttest_add_1(base);\n\ttest_sub_1(base);\n\treturn 0;\n}\n"));
    const std::string log = w.tools.joined();
    CB_CHECK(has(log, "powerpc-none-elf-as -a32|-be|-mregnames|-mpower7|-maltivec|-mvsx|-mvmx128|-R|-o"));
    CB_CHECK(has(log, "powerpc-none-elf-objcopy -O|binary|-j|.text|"));
    CB_CHECK(has(log, "clang-cl /nologo|/std:c++20|/O1|/fp:strict|-fno-strict-aliasing|-march=skylake|-Wno-everything|/I"));
    CB_CHECK(has(log, "|/I" + x.simde_dir().string() + "|"));                        // the runtime's header and SIMDe
    CB_CHECK(has(log, "FAKEVAR=fromvcvars CWD=work 2"));                             // built in the vcvars environment, in the work folder
    CB_CHECK(has(log, "|/Fo" + work.string() + "\\|"));                            // the objects go to the work folder

    // only the named tests
    InstructionTestOptions only;
    only.work = work;
    only.names = {"add", "nonexistent"};
    const InstructionTestResult one = x.instruction_tests(stand_in_translator(), stand_in_decoder(), only);
    CB_CHECK_EQ(one.tested, 1u);
    CB_CHECK(one.skipped.empty());
    CB_CHECK(!stdfs::exists(work / "out" / "sub.cpp"));                              // (the output folder starts empty)
});

CB_TEST("recompile.xenon.instruction_tests_report_why_they_cannot_run", [] {
    World w;
    Xenon x(w.config());
    const stdfs::path work = w.dir.path() / "work";
    InstructionTestOptions opt;
    opt.work = work;
    const auto run = [&](Xenon& on, const InstructionTestOptions& o) { return on.instruction_tests(stand_in_translator(), stand_in_decoder(), o); };
    // no binutils configured, or none there
    {
        Config c = w.config();
        c.ppc_binutils.reset();
        Xenon none(c);
        CB_CHECK_THROWS_AS(ToolError, (void)run(none, opt));
        c.ppc_binutils = w.dir.path() / "none";
        Xenon missing(c);
        CB_CHECK_THROWS_AS(ToolError, (void)run(missing, opt));
    }
    // the assembler rejects a test
    fs::write_text(x.tests_dir() / "bad" / "bad1.s", "BAD\n");
    try {
        (void)run(x, opt);
        CB_CHECK(false);
    } catch (const ToolError& e) {
        CB_CHECK(has(e.what(), "assembling bad1 failed: Error: bad instruction in bad1.s"));
    }
    stdfs::remove_all(x.tests_dir() / "bad");
    // the build of the tests fails
    fs::write_text(x.tests_dir() / "ok" / "ok1.s", test_source("test_ok_1"));
    w.tools.cc_fail = true;
    try {
        (void)run(x, opt);
        CB_CHECK(false);
    } catch (const ToolError& e) {
        CB_CHECK_EQ(e.tool_exit_code(), 2u);
        CB_CHECK(has(e.what(), "building the instruction tests failed"));
        CB_CHECK(has(e.output(), "cc stderr: error"));
    }
    w.tools.cc_fail = false;
    // no mismatch file, no options: the default work folder is under the state folder
    const InstructionTestResult plain = run(x, {});
    CB_CHECK_EQ(plain.tested, 1u);
    CB_CHECK(plain.mismatches.empty() && plain.failed.empty());     // (stderr of the test program is not a result)
    CB_CHECK(stdfs::exists(w.state / "ppc_tests" / "out" / "ok1.cpp"));
});
