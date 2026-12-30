#include "base/shipped.hpp"

#include "core/data_file.hpp"
#include "core/fs.hpp"
#include "core/testing.hpp"

namespace {

namespace fs = cb::fs;
namespace shipped = cb::shipped;
namespace stdfs = std::filesystem;

void write_files(const stdfs::path& root) {
    fs::write_text(root / "subsystems" / "Xbox360" / "src" / "xbox360" / "runtime" / "x360.cmake", "cmake");
    fs::write_text(root / "thirdparty" / "Bundled" / "simde" / "simde.h", "simde");
    fs::write_text(root / "config" / "knowledge" / "xbox360" / "ordinals.json", "[]");
    fs::write_text(root / "config" / "java" / "api_maps" / "a.json", "{}");
    fs::write_text(root / "config" / "translate" / "runtime" / "jrt.h", "jrt");
}

}  // namespace

CB_TEST("base.shipped.a_checkout_is_used_where_it_is", [] {
    const fs::ScopedTempDir dir("cb-shipped");
    write_files(dir.path());
    const stdfs::path java = dir.path() / "config" / "java";
    CB_CHECK(shipped::on_disk(java, dir.path() / "state") == java);
    CB_CHECK(fs::same_path(shipped::xbox360_root(dir.path(), dir.path() / "state"), dir.path()));
    CB_CHECK(!stdfs::exists(dir.path() / "state"));
});

CB_TEST("base.shipped.a_download_unpacks_a_part_when_it_is_needed", [] {
    const fs::ScopedTempDir dir("cb-shipped");
    const stdfs::path from = dir.path() / "from", state = dir.path() / "state";
    const auto download = [&](const char* name) {
        const stdfs::path root = dir.path() / name;
        const stdfs::path core = cb::data_file::carrier(root);
        std::string library("\x7F" "ELF\2");   // (a program file with no sections)
        library.resize(64, '\0');
        fs::write_file(core, cb::as_bytes(library));
        cb::data_file::write(from, core);
        return root;
    };
    write_files(from);
    fs::write_text(from / "config" / "java" / "old.h", "old");
    const stdfs::path first = download("first");
    const stdfs::path java = shipped::on_disk(first / "config" / "java", state);
    CB_CHECK_EQ(fs::read_text(java / "api_maps" / "a.json"), "{}");
    CB_CHECK_EQ(fs::read_text(java.parent_path() / "translate" / "runtime" / "jrt.h"), "jrt");   // what goes with it
    CB_CHECK(!stdfs::exists(java.parent_path().parent_path() / "thirdparty"));                   // and no more
    const stdfs::path game = shipped::xbox360_root(first, state);
    CB_CHECK_EQ(fs::read_text(game / "thirdparty" / "Bundled" / "simde" / "simde.h"), "simde");
    CB_CHECK(stdfs::is_regular_file(game / "subsystems" / "Xbox360" / "src" / "xbox360" / "runtime" / "x360.cmake"));
    CB_CHECK(stdfs::is_regular_file(game / "config" / "knowledge" / "xbox360" / "ordinals.json"));   // (a game's build reads it)

    // An update: what changed is written, what is gone goes, and what is the same keeps its time (a build does not start over).
    const stdfs::path same = java / "api_maps" / "a.json";
    const auto before = fs::last_write_time(same) - std::chrono::hours(1);
    fs::set_last_write_time(same, before);
    stdfs::remove(from / "config" / "java" / "old.h");
    fs::write_text(from / "config" / "translate" / "runtime" / "jrt.h", "newer");
    const stdfs::path second = download("second");
    CB_CHECK(shipped::on_disk(second / "config" / "java", state) == java);
    CB_CHECK_EQ(fs::read_text(java.parent_path() / "translate" / "runtime" / "jrt.h"), "newer");
    CB_CHECK(!stdfs::exists(java / "old.h"));
    CB_CHECK(fs::last_write_time(same) == before);
});
