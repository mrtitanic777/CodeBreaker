// A whole module with a function whose C faults where the original does not: it is built once more with its far pointers loaded late
// (ModuleBuilder::load_late), and as it still faults, from its instructions. Each round knows what the ones before it found, with the build cache off as well.
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <map>
#include <string>
#include <vector>

#include "build/own_tools.hpp"
#include "core/bytes.hpp"
#include "core/fs.hpp"
#include "core/process.hpp"
#include "core/testing.hpp"
#include "jobs/workers.hpp"

namespace {

using namespace cb;
using namespace cb::build;

constexpr std::string_view kModule =
    "int counted = 3;\n"
    "int _far _pascal _export LENGTH(char _far *s) { int n = 0; while (*s++) n++; return n; }\n"
    "char _far * _far _pascal _export AFTER(int c, char _far *s) { for (; *s; s++) if (*s == c) return s; return 0; }\n"
    "long _far _pascal _export FIND(int length, char _far *s) {\n"
    "    char _far *at;\n"
    "    for (;;) {\n"
    "        if (*s == 0) return 0;\n"
    "        if (counted == 3) {\n"
    "            at = AFTER('=', s);\n"
    "            if (at == 0) at = s + LENGTH(s);\n"
    "            if ((int)at - (int)s == length) { if (*at != 0) at++; return (long)at; }\n"
    "        }\n"
    "        s += LENGTH(s) + 1;\n"
    "    }\n"
    "}\n"
    "int _far _pascal _export COUNT(int by) { counted += by; return counted; }\n"
    "int _far _pascal ENTRY(void) { return 1; }\n";

// FIND's C, as the decompiler writes it but for the first line: that reads behind `a3`, a length, as if it were a selector, and for some arguments
// faults, with which the original returns. (WinCompiler loads no far pointer before it is used, so its own code gives no such function.)
constexpr std::string_view kFaultingFind =
    "LONG __stdcall16far __export FIND(a1,a2,a3)\n"
    "int a1;\n"
    "volatile int a2;\n"
    "int a3;\n"
    "{\n"
    "  int iVar1;\n"
    "  char __far *pcVar3;\n"
    "  \n"
    "  iVar1 = *(volatile char __far *)MK_FP(a3, 0);\n"
    "  for (;;) {\n"
    "    if (*(char __far *)MK_FP(a2, a1) == '\\0') {\n"
    "      return 0;\n"
    "    }\n"
    "    if (g_0000 == 3) {\n"
    "      pcVar3 = (char __far *)AFTER(a1,a2,0x3d);\n"
    "      if (pcVar3 == 0) {\n"
    "        iVar1 = LENGTH(a1,a2);\n"
    "        pcVar3 = (char __far *)MAKELONG(a1 + iVar1,a2);\n"
    "      }\n"
    "      if ((int)FP_OFF(pcVar3) - a1 == a3) {\n"
    "        return (LONG)MAKELONG(FP_OFF(pcVar3) + (*pcVar3 != '\\0'),FP_SEG(pcVar3));\n"
    "      }\n"
    "    }\n"
    "    a1 = a1 + LENGTH(a1,a2) + 1;\n"
    "  }\n"
    "}\n";

void run_own_tool(own_tools::Tool tool, const std::vector<std::string>& words, const std::filesystem::path& dir) {
    const ToolOutcome r = own_tools::run(tool, Processor::i86, words, dir, {});
    CB_CHECK_EQ(r.out + std::to_string(r.exit_code), r.out + "0");
}

std::size_t times(std::string_view said, std::string_view text) {
    std::size_t n = 0;
    for (std::size_t at = said.find(text); at != std::string_view::npos; at = said.find(text, at + 1)) ++n;
    return n;
}

}  // namespace

CB_TEST("build.late_pointers.a_module_is_the_same_without_the_cache", [] {
    if (!own_tools::available()) throw testing::Skipped("needs the build tools in the kernel");
    const std::filesystem::path program = jobs::WorkerLauncher::for_this_program().exe().parent_path() / fs::program_file("CodeBreaker");
    if (!std::filesystem::exists(program)) throw testing::Skipped("needs CodeBreaker beside the tests");
    const fs::ScopedTempDir dir("latebuild");
    fs::write_text(dir.path() / "late.c", kModule);
    fs::write_text(dir.path() / "late.def", "LIBRARY LATE\nEXETYPE WINDOWS\nCODE PRELOAD MOVEABLE DISCARDABLE\nDATA PRELOAD MOVEABLE SINGLE\n"
                                            "EXPORTS\n LENGTH @1\n AFTER @2\n FIND @3\n COUNT @4\n");
    run_own_tool(own_tools::Tool::Compiler, {"/c", "/ASw", "/Gsw", "/G2", "/Os", "/Zl", "late.c"}, dir.path());
    run_own_tool(own_tools::Tool::Linker, {"late.obj,late.dll,late.map,,late.def;"}, dir.path());
    fs::make_dirs(dir.path() / "by_hand");
    fs::write_text(dir.path() / "by_hand" / "FIND.c", kFaultingFind);
    std::map<std::string, Bytes> images;
    for (const std::string no_cache : {"", "1"}) {
        const std::filesystem::path out = dir.path() / ("out" + no_cache);
        process::ProcessSpec spec;
        spec.argv = {fs::to_text(program), "build", fs::to_text(dir.path() / "late.dll"), "--module", "--out", fs::to_text(out)};
        spec.env = {{"CB_NO_CACHE", no_cache}, {"CB_OWN_FRONT", "1"}, {"CB_C_FROM", fs::to_text(dir.path() / "by_hand")}, {"CB_STATE", fs::to_text(dir.path() / ("state" + no_cache))},
                    {"CB_SERVICE", "off"},     {"CB_JOBS", "2"}};
        spec.env_remove = {"CB_WLINK", "CB_WCC", "CB_WASM"};
        spec.err = process::Capture::Merge;
        spec.timeout = std::chrono::minutes(5);   // (some seconds)
        const process::ProcessResult r = process::run(spec);
        CB_CHECK(!r.timed_out);
        CB_CHECK_EQ(static_cast<std::int64_t>(r.exit_code), 0);
        const std::string said(as_text(r.out));
        CB_CHECK_EQ(times(said, "1 only fault: their far pointers loaded where they are used"), 1u);
        CB_CHECK_EQ(times(said, "running 5 functions rebuilt from C"), 2u);
        CB_CHECK_EQ(times(said, "1 do not do what the original does: rebuilt from their instructions"), 1u);
        CB_CHECK_EQ(times(said, "4 with every instruction of the original run"), 1u);
        if (std::filesystem::exists(out / "late.dll")) images[no_cache] = fs::read_file(out / "late.dll");
    }
    CB_CHECK_EQ(images.size(), 2u);
    CB_CHECK(images[""] == images["1"]);
});
