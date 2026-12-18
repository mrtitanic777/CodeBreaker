#include "recompile/project.hpp"

#include "core/error.hpp"
#include "core/fs.hpp"
#include "core/testing.hpp"
#include "core/text.hpp"

namespace {

namespace pj = cb::recompile::project;
namespace stdfs = std::filesystem;

}  // namespace

CB_TEST("recompile.project.command_usage_and_runtimes", [] {
    cb::fs::ScopedTempDir tmp("cbproject");
    pj::CommandHooks hooks{.recompiler = {}, .locate_title = nullptr, .store = cb::store::converted::Store(tmp.path() / "Converted")};
    std::vector<std::string> said;
    const auto say = [&](std::string_view line) { said.emplace_back(line); };

    CB_CHECK_EQ(pj::run_command(hooks, {}, say), 2);
    CB_CHECK(said.size() == 1 && said[0].starts_with("codebreaker recompile-project <title>"));
    CB_CHECK(said[0].find("[--runtime x360]") != std::string::npos);
    CB_CHECK(said[0].find("rexglue") == std::string::npos);
    said.clear();
    const std::vector<std::string> flag_first = {"-o", "x"};
    CB_CHECK_EQ(pj::run_command(hooks, flag_first, say), 2);
    said.clear();
    const std::vector<std::string> dangling = {"prog.xex", "--runtime"};
    CB_CHECK_THROWS_AS(cb::UsageError, (void)pj::run_command(hooks, dangling, say));

    // the rexglue runtime was removed: it is a usage error, and nothing is written
    const std::string out = cb::fs::to_text(tmp.path() / "game");
    const std::vector<std::string> rexglue = {"Sample_XENON.exe", "--runtime", "rexglue", "-o", out};
    said.clear();
    CB_CHECK_EQ(pj::run_command(hooks, rexglue, say), 2);
    CB_CHECK_EQ(said.size(), std::size_t{1});
    CB_CHECK(said[0].starts_with("--runtime: rexglue is not a runtime"));
    CB_CHECK(!stdfs::exists(tmp.path() / "game"));
});

CB_TEST("recompile.project.command_x360_without_a_title", [] {
    cb::fs::ScopedTempDir tmp("cbproject");
    cb::fs::write_text(tmp.path() / "not_a_title.bin", "nothing");
    pj::CommandHooks hooks{.recompiler = {},
                           .locate_title = [](const stdfs::path&) { return std::optional<pj::TitleFiles>(); },
                           .store = cb::store::converted::Store(tmp.path() / "Converted")};
    std::vector<std::string> said;
    const std::string path = cb::fs::to_text(tmp.path() / "not_a_title.bin");
    const std::vector<std::string> args = {path};
    CB_CHECK_EQ(pj::run_command(hooks, args, [&](std::string_view line) { said.emplace_back(line); }), 1);
    CB_CHECK_EQ(said.size(), std::size_t{1});
    CB_CHECK_EQ(said[0], path + ": no Xbox 360 title found (a default.xex in a package, disc image or folder)");
});
