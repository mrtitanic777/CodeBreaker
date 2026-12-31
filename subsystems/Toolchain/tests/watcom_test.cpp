#include "toolchain/watcom.hpp"

#include "core/fs.hpp"
#include "core/testing.hpp"

namespace {

using namespace cb;
using namespace cb::toolchain::watcom;

}  // namespace

CB_TEST("toolchain.watcom.tools_by_name", [] {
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
