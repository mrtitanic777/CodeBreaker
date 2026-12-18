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

CB_TEST("core.tools.every_proving_program_has_one_spec_in_order", [] {
    const auto& all = tools::programs();
    for (std::size_t i = 0; i < all.size(); ++i) {
        CB_CHECK(static_cast<std::size_t>(all[i].program) == i);
        CB_CHECK(!all[i].order.empty());
        CB_CHECK(tools::spec_named(all[i].id) == &all[i]);
    }
    CB_CHECK(all.size() == static_cast<std::size_t>(tools::Program::zig) + 1);
    CB_CHECK(tools::spec_named("no-such-tool") == nullptr);
    CB_CHECK(tools::spec(tools::Program::mingw_clang).id == "clang");
});

CB_TEST("core.tools.a_programs_variable_wins_when_it_names_a_file", [] {
    fs::ScopedTempDir dir("tools");
    fs::write_text(dir.path() / "prog", "x");
    for (const tools::ProgramSpec& s : tools::programs()) {
        const tools::Where& first = s.order.front();
        if (first.kind != tools::Where::Kind::variable) continue;
        {
            fs::ScopedEnv set(first.what, fs::to_text(dir.path() / "prog"));
            CB_CHECK(fs::same_path(*tools::find(s.program), dir.path() / "prog"));
        }
        {
            fs::ScopedEnv set(first.what, fs::to_text(dir.path() / "not-there"));   // (a variable naming no file is passed over)
            const auto found = tools::find(s.program);
            CB_CHECK(!found || !fs::same_path(*found, dir.path() / "not-there"));
        }
    }
});

CB_TEST("core.tools.patterns_take_each_folder_in_name_order", [] {
    using W = tools::Where;
    fs::ScopedTempDir dir("tools");
    fs::write_text(dir.path() / "scala" / "scala3-3.5" / "bin" / "scalac.bat", "x");
    fs::write_text(dir.path() / "scala" / "scala3-3.4" / "bin" / "scalac.bat", "x");
    fs::write_text(dir.path() / "fpc" / "bin" / "x86_64-win64" / "fpc.exe", "x");
    fs::ScopedEnv toolchains("CB_TOOLCHAINS", fs::to_text(dir.path()));
    CB_CHECK(fs::same_path(*tools::find({W{W::Kind::toolchains, "scala/*/bin/scalac.bat"}}),
                           dir.path() / "scala" / "scala3-3.4" / "bin" / "scalac.bat"));
    CB_CHECK(fs::same_path(*tools::find({W{W::Kind::toolchains, "no/*/x.exe"}, W{W::Kind::toolchains, "fpc/bin/*/fpc.exe"}}),
                           dir.path() / "fpc" / "bin" / "x86_64-win64" / "fpc.exe"));
    CB_CHECK(tools::find({W{W::Kind::windows_toolchains, "fpc/bin/*/fpc.exe"}}).has_value() == kWindows);
    const std::string root = fs::to_text(dir.path());
    CB_CHECK(fs::same_path(*tools::find({W{W::Kind::fixed, root + "/fpc/bin/*/fpc.exe"}}), dir.path() / "fpc" / "bin" / "x86_64-win64" / "fpc.exe"));
    CB_CHECK(!tools::find({W{W::Kind::fixed, root + "/fpc/*/fpc.exe"}}).has_value());
});
