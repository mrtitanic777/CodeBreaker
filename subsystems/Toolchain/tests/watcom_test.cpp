#include "toolchain/watcom.hpp"

#include "core/fs.hpp"
#include "core/sys.hpp"
#include "core/testing.hpp"

namespace {

using namespace cb;
using namespace cb::toolchain::watcom;

// The tool a folder gives: its own file, or the bare name where this program does the work (whatever the folder holds).
bool gives(const std::filesystem::path& tool, const std::filesystem::path& file, std::string_view name) {
    return is_replaced() ? fs::to_text(tool) == std::string(name) + ".exe" : file.empty() ? tool.empty() : fs::same_path(tool, file);
}

}  // namespace

CB_TEST("toolchain.watcom.tools_and_environment", [] {
    fs::ScopedTempDir dir("watcom");
    fs::make_dirs(dir.path() / "binnt64");
    fs::write_file(dir.path() / "binnt64" / "wcc386.exe", Bytes{1});
    fs::write_file(dir.path() / "binnt64" / "wlink.exe", Bytes{1});
    const OpenWatcom ow(dir.path());
    CB_CHECK(gives(ow.tool("wlink"), dir.path() / "binnt64" / "wlink.exe", "wlink"));
    CB_CHECK(gives(ow.tool("wlink.exe"), dir.path() / "binnt64" / "wlink.exe", "wlink"));
    CB_CHECK(gives(ow.cc(Target::Win32), dir.path() / "binnt64" / "wcc386.exe", "wcc386"));
    CB_CHECK(gives(ow.cc(Target::Win16), {}, "wcc"));   // wcc is not installed: empty, not a bad path
    CB_CHECK(gives(OpenWatcom(std::filesystem::path()).tool("wlink"), {}, "wlink"));
    CB_CHECK(ow.tool("wmake").empty());   // none of ours: the folder's, or none

    const auto inc32 = ow.include_dirs(Target::Win32);
    CB_CHECK_EQ(inc32.size(), 2u);
    CB_CHECK(fs::same_path(inc32[0], dir.path() / "h"));
    CB_CHECK(fs::same_path(inc32[1], dir.path() / "h" / "nt"));
    CB_CHECK(fs::same_path(ow.include_dirs(Target::Win16)[1], dir.path() / "h" / "win"));
    CB_CHECK(fs::same_path(ow.lib_dir(Target::Win16), dir.path() / "lib286" / "win"));
    CB_CHECK(fs::same_path(ow.lib_dir(Target::Win32), dir.path() / "lib386" / "nt"));

    const fs::ScopedEnv linker("CB_WLINK", std::nullopt), assembler("CB_WASM", std::nullopt);
    CB_CHECK_EQ(ow.library_folder_lines(Target::Win32).empty(), is_replaced());
    if (is_replaced()) {   // our own tools need nothing of the folder ...
        CB_CHECK(ow.environment(Target::Win32).empty());
        CB_CHECK(ow.environment(Target::Win16).empty());
    }
    const fs::ScopedEnv chosen("CB_WLINK", "x86link");   // ... its linker does, and its compiler the headers as well
    CB_CHECK(!ow.library_folder_lines(Target::Win32).empty());
    const fs::ScopedEnv path("PATH", "C:\\somewhere");
    const auto env = ow.environment(Target::Win32);
    CB_CHECK(fs::same_path(env.at("WATCOM"), dir.path()));
    CB_CHECK_EQ(env.at("PATH"), fs::to_text(dir.path() / "binnt64") + (sys::kWindows ? ";" : ":") + "C:\\somewhere");
    CB_CHECK_EQ(env.contains("INCLUDE"), !is_replaced());
    CB_CHECK(fs::same_path(env.at("WLINK_LNK"), dir.path() / "binnt64" / "wlink.lnk"));
    CB_CHECK(env.contains("NoDefaultCurrentDirectoryInExePath"));
});

CB_TEST("toolchain.watcom.what_can_be_started", [] {
    fs::ScopedTempDir dir("watcom");
    fs::write_file(dir.path() / "wlink.exe", Bytes{1});
    CB_CHECK(can_start(dir.path() / "wlink.exe"));
    CB_CHECK(!can_start(dir.path() / "wasm.exe"));   // a path is a file, also where this program does its work
    CB_CHECK(!can_start({}));
    CB_CHECK(!can_start("wmake.exe"));               // none of ours
    CB_CHECK_EQ(can_start("wlink.exe"), is_replaced());
    CB_CHECK(compiler_name() == (is_replaced() ? "WinCompiler" : "OpenWatcom"));
    // Without a folder there is a tool only where this program is the tool.
    CB_CHECK_EQ(fs::to_text(OpenWatcom(std::filesystem::path()).tool("wasm")), is_replaced() ? "wasm.exe" : "");
});

CB_TEST("toolchain.watcom.an_openwatcom_for_linux_serves_there", [] {
    fs::ScopedTempDir dir("watcom");
    for (const char* file : {"binl64/wcc", "binl64/wlink", "binl64/wlink.lnk", "binnt64/wcc.exe", "binnt64/wlink.exe"}) {
        fs::make_dirs((dir.path() / file).parent_path());
        fs::write_file(dir.path() / file, Bytes{1});
    }
    const OpenWatcom ow(dir.path());
    CB_CHECK(gives(ow.tool("wcc"), dir.path() / (sys::kWindows ? "binnt64/wcc.exe" : "binl64/wcc"), "wcc"));
    CB_CHECK(gives(ow.tool("wlink.exe"), dir.path() / (sys::kWindows ? "binnt64/wlink.exe" : "binl64/wlink"), "wlink"));
    CB_CHECK(gives(ow.tool("wasm"), {}, "wasm"));
});

CB_TEST("toolchain.watcom.the_32_bit_tools_serve_where_the_64_bit_ones_are_missing_or_cannot_run", [] {
    fs::ScopedTempDir dir("watcom");
    CB_CHECK(fs::same_path(OpenWatcom(dir.path()).bin_dir(), dir.path() / "binnt64"));   // (neither is there)
    fs::write_file(dir.path() / "binnt" / "wcc386.exe", Bytes{1});
    const OpenWatcom ow(dir.path());
    const fs::ScopedEnv chosen("CB_WLINK", "x86link");
    CB_CHECK(gives(ow.cc(Target::Win32), dir.path() / "binnt" / "wcc386.exe", "wcc386"));
    CB_CHECK(ow.environment(Target::Win32).at("PATH").starts_with(fs::to_text(dir.path() / "binnt")));
    CB_CHECK(fs::same_path(ow.environment(Target::Win32).at("WLINK_LNK"), dir.path() / "binnt" / "wlink.lnk"));
});

CB_TEST("toolchain.watcom.root_from_settings_or_environment", [] {
    {
        const fs::ScopedEnv unset("CB_OPENWATCOM", std::nullopt);
        CB_CHECK(fs::same_path(OpenWatcom::from_settings("C:/ow/rel").root(), "C:/ow/rel"));
    }
    {
        const fs::ScopedEnv set("CB_OPENWATCOM", "D:/elsewhere");
        CB_CHECK(fs::same_path(OpenWatcom::from_settings("C:/ow/rel").root(), "D:/elsewhere"));
    }
    {
        const fs::ScopedEnv empty("CB_OPENWATCOM", "");   // an empty variable does not override
        CB_CHECK(fs::same_path(OpenWatcom::from_settings("C:/ow/rel").root(), "C:/ow/rel"));
    }
});
