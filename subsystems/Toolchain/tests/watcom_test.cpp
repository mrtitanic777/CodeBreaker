#include "toolchain/watcom.hpp"

#include "core/fs.hpp"
#include "core/sys.hpp"
#include "core/testing.hpp"

namespace {

using namespace cb;
using namespace cb::toolchain::watcom;

}  // namespace

CB_TEST("toolchain.watcom.tools_and_environment", [] {
    fs::ScopedTempDir dir("watcom");
    fs::make_dirs(dir.path() / "binnt64");
    fs::write_file(dir.path() / "binnt64" / "wcc386.exe", Bytes{1});
    fs::write_file(dir.path() / "binnt64" / "wlink.exe", Bytes{1});
    const OpenWatcom ow(dir.path());
    // the bare name, whatever the folder holds: this program does the work
    CB_CHECK_EQ(fs::to_text(ow.tool("wlink")), "wlink.exe");
    CB_CHECK_EQ(fs::to_text(ow.tool("wlink.exe")), "wlink.exe");
    CB_CHECK_EQ(fs::to_text(ow.cc(Target::Win32)), "wcc386.exe");
    CB_CHECK_EQ(fs::to_text(ow.cc(Target::Win16)), "wcc.exe");
    CB_CHECK_EQ(fs::to_text(OpenWatcom(std::filesystem::path()).tool("wasm")), "wasm.exe");
    CB_CHECK(ow.tool("wmake").empty());   // none of ours

    CB_CHECK(fs::same_path(ow.lib_dir(Target::Win16), dir.path() / "lib286" / "win"));
    CB_CHECK(fs::same_path(ow.lib_dir(Target::Win32), dir.path() / "lib386" / "nt"));

    const fs::ScopedEnv linker("CB_WLINK", std::nullopt), assembler("CB_WASM", std::nullopt);
    CB_CHECK(ow.library_folder_lines(Target::Win32).empty());   // our own tools need nothing of the folder ...
    CB_CHECK(ow.environment().empty());
    const fs::ScopedEnv chosen("CB_WLINK", "x86link");   // ... its linker does
    CB_CHECK(!ow.library_folder_lines(Target::Win32).empty());
    const fs::ScopedEnv path("PATH", "C:\\somewhere");
    const auto env = ow.environment();
    CB_CHECK(fs::same_path(env.at("WATCOM"), dir.path()));
    CB_CHECK_EQ(env.at("PATH"), fs::to_text(dir.path() / "binnt64") + (sys::kWindows ? ";" : ":") + "C:\\somewhere");
    CB_CHECK(!env.contains("INCLUDE"));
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
    CB_CHECK(can_start("wlink.exe"));
});

CB_TEST("toolchain.watcom.an_openwatcom_for_linux_serves_there", [] {
    fs::ScopedTempDir dir("watcom");
    for (const char* file : {"binl64/wcc", "binl64/wlink", "binl64/wlink.lnk", "binnt64/wcc.exe", "binnt64/wlink.exe"}) {
        fs::make_dirs((dir.path() / file).parent_path());
        fs::write_file(dir.path() / file, Bytes{1});
    }
    const OpenWatcom ow(dir.path());
    CB_CHECK(fs::same_path(ow.bin_dir(), dir.path() / (sys::kWindows ? "binnt64" : "binl64")));
});

CB_TEST("toolchain.watcom.the_32_bit_tools_serve_where_the_64_bit_ones_are_missing_or_cannot_run", [] {
    fs::ScopedTempDir dir("watcom");
    CB_CHECK(fs::same_path(OpenWatcom(dir.path()).bin_dir(), dir.path() / "binnt64"));   // (neither is there)
    fs::write_file(dir.path() / "binnt" / "wcc386.exe", Bytes{1});
    const OpenWatcom ow(dir.path());
    const fs::ScopedEnv chosen("CB_WLINK", "x86link");
    CB_CHECK(ow.environment().at("PATH").starts_with(fs::to_text(dir.path() / "binnt")));
    CB_CHECK(fs::same_path(ow.environment().at("WLINK_LNK"), dir.path() / "binnt" / "wlink.lnk"));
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
