#include "toolchain/wincompiler.hpp"

#include "core/fs.hpp"
#include "core/testing.hpp"
#include "toolchain/old_names.hpp"

namespace {

using namespace cb;
using namespace cb::toolchain;

}  // namespace

CB_TEST("toolchain.wincompiler.tools_by_name", [] {
    CB_CHECK_EQ(fs::to_text(wincompiler::compiler(wincompiler::Target::Win16)), "cb_cc16.exe");
    CB_CHECK_EQ(fs::to_text(wincompiler::compiler(wincompiler::Target::Win32)), "cb_cc32.exe");
    CB_CHECK_EQ(fs::to_text(wincompiler::assembler()), "cb_asm.exe");
    CB_CHECK_EQ(fs::to_text(wincompiler::linker()), "cb_link.exe");
});

CB_TEST("toolchain.wincompiler.what_can_be_started", [] {
    fs::ScopedTempDir dir("wincompiler");
    fs::write_file(dir.path() / "cb_link.exe", Bytes{1});
    CB_CHECK(wincompiler::can_start(dir.path() / "cb_link.exe"));
    CB_CHECK(!wincompiler::can_start(dir.path() / "cb_asm.exe"));   // a path is a file, also where this program does its work
    CB_CHECK(!wincompiler::can_start({}));
    CB_CHECK(!wincompiler::can_start("cb_make.exe"));               // none of ours
    CB_CHECK(wincompiler::can_start(wincompiler::linker()));
});

CB_TEST("toolchain.old_names.a_tool_is_found_by_its_old_name_too", [] {
    CB_CHECK_EQ(old_names::tool_today("wcc"), wincompiler::kCompiler16);
    CB_CHECK_EQ(old_names::tool_today("wcc386"), wincompiler::kCompiler32);
    CB_CHECK_EQ(old_names::tool_today("wasm"), wincompiler::kAssembler);
    CB_CHECK_EQ(old_names::tool_today("wlink"), wincompiler::kLinker);
    CB_CHECK_EQ(old_names::tool_today("cl"), "cl");
    CB_CHECK(wincompiler::can_start("wlink.exe"));
    CB_CHECK(!wincompiler::can_start("wmake.exe"));   // (never one of ours)
});
