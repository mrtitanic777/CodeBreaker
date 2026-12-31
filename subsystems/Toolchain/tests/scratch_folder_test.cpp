#include "toolchain/scratch_folder.hpp"

#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "core/file_lock.hpp"
#include "core/fs.hpp"
#include "core/process.hpp"
#include "core/sys.hpp"
#include "core/testing.hpp"
#include "core/text.hpp"

namespace {

namespace stdfs = std::filesystem;
using cb::toolchain::ScratchFolder;

struct Place {
    cb::fs::ScopedTempDir dir{"cb-scratch"};
    stdfs::path at(const std::string& name) const { return dir.path() / name; }
    // A file two folders down in the folder of that name, as a killed program leaves it.
    stdfs::path left(const std::string& name) const {
        const stdfs::path file = at(name) / "reconstruct" / "pe" / "f0000.c";
        cb::fs::write_text(file, "int f;\n");
        return file;
    }
};

// A link to a folder that needs no rights: a junction on Windows.
bool link_folder(const stdfs::path& link, const stdfs::path& to) {
    if (!cb::sys::kWindows) {
        std::error_code ec;
        stdfs::create_directory_symlink(to, link, ec);
        return !ec;
    }
    const auto named = [](const stdfs::path& p) { return cb::text::replace_all(cb::fs::to_text(p), "/", "\\"); };     // (mklink takes / for a switch)
    cb::process::ProcessSpec spec;
    spec.argv = {"cmd", "/c", "mklink", "/J", named(link), named(to)};
    spec.out = spec.err = cb::process::Capture::Discard;
    return cb::process::run(spec).exit_code == 0;
}

CB_TEST("toolchain.scratch_folder.goes_when_the_program_ends", [] {
    const Place place;
    stdfs::path folder;
    {
        const ScratchFolder own(place.dir.path(), false);
        folder = own.path();
        CB_CHECK_EQ(folder.filename().string(), "bodyverify");
        cb::fs::write_text(folder / "decompiler" / "a.dll" / "description.txt", "x");
    }
    CB_CHECK(!stdfs::exists(folder));
    try {   // (and when it ends by an error that it reports)
        const ScratchFolder own(place.dir.path(), false);
        cb::fs::write_text(own.path() / "a.c", "x");
        throw std::runtime_error("the module cannot be read");
    } catch (const std::runtime_error&) {
    }
    CB_CHECK(!stdfs::exists(folder));
});

CB_TEST("toolchain.scratch_folder.what_a_killed_program_left_goes", [] {
    const Place place;
    const stdfs::path mine = place.left("bodyverify"), third = place.left("bodyverify-3"), aside = place.left("bodyverify-4.old");
    const stdfs::path other = place.left("somebody-elses"), beyond = place.left("bodyverify-65"), alike = place.left("bodyverify-3b");
    ScratchFolder own(place.dir.path(), false);
    CB_CHECK_EQ(own.path().filename().string(), "bodyverify");
    CB_CHECK(!stdfs::exists(mine));             // (at once)
    own.finish_clearing();
    CB_CHECK(!stdfs::exists(place.at("bodyverify.old")));
    CB_CHECK(!stdfs::exists(place.at("bodyverify-3")));
    CB_CHECK(!stdfs::exists(place.at("bodyverify-4.old")));
    for (const stdfs::path& p : {other, beyond, alike}) CB_CHECK(stdfs::exists(p));
});

CB_TEST("toolchain.scratch_folder.a_held_one_is_left_alone", [] {
    const Place place;
    ScratchFolder first(place.dir.path(), false);
    first.finish_clearing();        // (it too looks for what is left: a program takes its lock before it writes, this test cannot)
    cb::fs::write_text(first.path() / "f0000.c", "x");
    const stdfs::path theirs = place.left("bodyverify-3");
    const std::optional<cb::file_lock::FileLock> held = cb::file_lock::try_acquire(place.at("bodyverify-3.lock"));
    CB_CHECK(held.has_value());
    {
        ScratchFolder second(place.dir.path(), false);
        CB_CHECK_EQ(second.path().filename().string(), "bodyverify-2");
        second.finish_clearing();
    }
    CB_CHECK(stdfs::exists(first.path() / "f0000.c"));
    CB_CHECK(stdfs::exists(theirs));
});

CB_TEST("toolchain.scratch_folder.without_a_free_one_nothing_is_deleted", [] {
    const Place place;
    std::vector<cb::file_lock::FileLock> held;
    for (int n = 1; n <= 64; ++n) held.push_back(std::move(cb::file_lock::try_acquire(place.at(n == 1 ? "bodyverify.lock" : "bodyverify-" + std::to_string(n) + ".lock")).value()));
    const stdfs::path theirs = place.left("bodyverify");
    stdfs::path file;
    {
        ScratchFolder own(place.dir.path(), false);
        file = own.path() / "a.c";
        cb::fs::write_text(file, "x");
        own.finish_clearing();
        CB_CHECK(own.path() != place.at("bodyverify"));     // (its holder deletes that one when it ends)
    }
    CB_CHECK(stdfs::exists(theirs));
    CB_CHECK(stdfs::exists(file));
});

CB_TEST("toolchain.scratch_folder.kept_files_stay_until_somebody_deletes_them", [] {
    const Place place;
    const stdfs::path file = place.at("bodyverify") / "f0000.c";
    {
        const ScratchFolder own(place.dir.path(), true);
        cb::fs::write_text(own.path() / "f0000.c", "x");
    }
    CB_CHECK(stdfs::exists(file));
    {
        ScratchFolder next(place.dir.path(), false);
        CB_CHECK_EQ(next.path().filename().string(), "bodyverify-2");
        next.finish_clearing();
    }
    CB_CHECK(stdfs::exists(file));
    CB_CHECK_EQ(ScratchFolder(place.dir.path(), true).path().filename().string(), "bodyverify");
    CB_CHECK(stdfs::exists(file));
    cb::fs::remove_tree(place.at("bodyverify"));
    CB_CHECK_EQ(ScratchFolder(place.dir.path(), false).path().filename().string(), "bodyverify");
});

CB_TEST("toolchain.scratch_folder.follows_no_link", [] {
    const Place place;
    const stdfs::path inside = place.left("elsewhere"), whole = place.left("another");
    cb::fs::write_text(place.at("bodyverify") / "a.c", "x");
    if (!link_folder(place.at("bodyverify") / "linked", place.at("elsewhere")) || !link_folder(place.at("bodyverify-2"), place.at("another")))
        throw cb::testing::Skipped("no links can be made here");
    CB_CHECK(cb::fs::is_link(place.at("bodyverify-2")));
    {
        ScratchFolder own(place.dir.path(), false);
        own.finish_clearing();
        CB_CHECK(!stdfs::exists(place.at("bodyverify.old")));
        CB_CHECK(link_folder(own.path() / "linked", place.at("elsewhere")) || !stdfs::exists(own.path()));
        ScratchFolder linked(place.dir.path(), false);      // (the second is a link: it is used, and nothing in it is deleted)
        CB_CHECK_EQ(linked.path().filename().string(), "bodyverify-2");
    }
    CB_CHECK(stdfs::exists(inside));
    CB_CHECK(stdfs::exists(whole));

    // The same when the folder over all of them is a link.
    const stdfs::path file = place.left("real/bodyverify");
    CB_CHECK(link_folder(place.at("parent"), place.at("real")));
    {
        ScratchFolder own(place.at("parent"), false);
        own.finish_clearing();
    }
    CB_CHECK(stdfs::exists(file));
});

}  // namespace
