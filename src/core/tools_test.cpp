// Tests of core/tools: each lookup takes its environment variable first, the checkout's toolchains/ folder is found by name,
// and what exists on Windows only is not found elsewhere.
#include "core/tools.hpp"

#include "core/fs.hpp"
#include "core/testing.hpp"

using namespace cb;
namespace stdfs = std::filesystem;

namespace {
#ifdef _WIN32
constexpr bool kWindows = true;
#else
constexpr bool kWindows = false;
#endif
}  // namespace

CB_TEST("core.tools.the_environment_names_each_tool_first", [] {
    fs::ScopedTempDir dir("tools");
    fs::write_text(dir.path() / "my-clang", "x");
    fs::ScopedEnv clang("CB_CLANG", fs::to_text(dir.path() / "my-clang"));
    fs::ScopedEnv vs("CB_VISUAL_STUDIO", fs::to_text(dir.path() / "vs"));
    fs::ScopedEnv vcvars("CB_VCVARS", fs::to_text(dir.path() / "vcvars64.bat"));
    fs::ScopedEnv msys("CB_MSYS2", fs::to_text(dir.path() / "msys64"));
    CB_CHECK(fs::same_path(*tools::clang(), dir.path() / "my-clang"));
    CB_CHECK(fs::same_path(*tools::visual_studio(), dir.path() / "vs"));
    CB_CHECK(fs::same_path(*tools::vcvars64(), dir.path() / "vcvars64.bat"));
    CB_CHECK(fs::same_path(*tools::msys2(), dir.path() / "msys64"));
    // (a Visual Studio that is not there has no LLVM in it)
    CB_CHECK(!tools::visual_studio_llvm("clang").has_value());
});

CB_TEST("core.tools.the_toolchains_folder_is_found_by_name", [] {
    fs::ScopedTempDir dir("tools");
    fs::write_text(dir.path() / "ldc" / "bin" / "ldc2.exe", "x");
    fs::ScopedEnv toolchains("CB_TOOLCHAINS", fs::to_text(dir.path()));
    CB_CHECK(fs::same_path(*tools::in_toolchains("ldc/bin/ldc2.exe"), dir.path() / "ldc" / "bin" / "ldc2.exe"));
    CB_CHECK(!tools::in_toolchains("no/such/program.exe").has_value());
    CB_CHECK(tools::windows_toolchain_program("ldc/bin/ldc2.exe").has_value() == kWindows);   // (the toolchains' copies are Windows builds)
});

CB_TEST("core.tools.windows_installs_are_not_found_elsewhere", [] {
    fs::ScopedEnv vs("CB_VISUAL_STUDIO", std::nullopt);
    fs::ScopedEnv vcvars("CB_VCVARS", std::nullopt);
    fs::ScopedEnv msys("CB_MSYS2", std::nullopt);
    if (!kWindows) {
        CB_CHECK(!tools::visual_studio().has_value());
        CB_CHECK(!tools::vcvars64().has_value());
        CB_CHECK(!tools::msys2().has_value());
    }
    // (whatever is found is there)
    if (const auto found = tools::visual_studio()) CB_CHECK(stdfs::is_directory(*found));
    if (const auto bat = tools::vcvars64()) CB_CHECK(stdfs::is_regular_file(*bat));
});
