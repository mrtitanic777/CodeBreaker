// Tests of many programs decompiled in one go (engine/decompile_many): what is found in a folder, where each one's source goes, and a run in the
// tests' worker program over DOS programs made here.
#include "engine/decompile_many.hpp"

#include <algorithm>

#include "base/tree_config.hpp"
#include "core/env.hpp"
#include "core/error.hpp"
#include "core/fs.hpp"
#include "core/log.hpp"
#include "core/testing.hpp"

using namespace cb;
using namespace cb::engine;
namespace stdfs = std::filesystem;

namespace {

// A .COM program that prints a letter and ends.
Bytes program_printing(std::uint8_t letter) {
    return {0xE8, 0x05, 0x00,          // call print
            0xB8, 0x00, 0x4C,          // mov ax, 4C00h
            0xCD, 0x21,                // int 21h
            0xB2, letter,              // print: mov dl, letter
            0xB4, 0x02,                // mov ah, 2
            0xCD, 0x21, 0xC3};         // int 21h / ret
}

void make_programs(const stdfs::path& in) {
    fs::make_dirs(in / "a");
    fs::make_dirs(in / "b");
    fs::write_file(in / "a" / "one.com", program_printing('A'));
    fs::write_file(in / "b" / "one.com", program_printing('A'));   // (the same file)
    fs::write_file(in / "b" / "two.com", program_printing('B'));
    fs::write_text(in / "b" / "notes.txt", "not a program\n");
}

stdfs::path beside_the_tests(std::string_view name) {
    return jobs::WorkerLauncher::for_this_program().exe().parent_path() / fs::program_file(name);
}

config::Config checkout_config() {
    try {
        return cb::testing::config_of_this_tree();
    } catch (const Error&) {
        throw cb::testing::Skipped("needs the checkout's configuration");
    }
}

}  // namespace

CB_TEST("engine.decompile_many.finds_the_programs_of_a_folder_and_lays_their_source_out_as_they_are", [] {
    const fs::ScopedTempDir dir("cb-many");
    make_programs(dir.path());
    const std::vector<stdfs::path> found = decompile_many::programs_in(dir.path());
    CB_CHECK(found == (std::vector<stdfs::path>{dir.path() / "a" / "one.com", dir.path() / "b" / "one.com", dir.path() / "b" / "two.com"}));
    const std::vector<decompile_many::Item> items = decompile_many::placed(found, stdfs::path("out"));
    CB_CHECK(*items.at(0).out == stdfs::path("out") / "a" / "one.com.c");
    CB_CHECK(*items.at(1).out == stdfs::path("out") / "b" / "one.com.c");
    // programs of one folder: no folder of their own; without a place, each goes to its project folder
    CB_CHECK(*decompile_many::placed({found[1], found[2]}, stdfs::path("out")).at(1).out == stdfs::path("out") / "two.com.c");
    CB_CHECK(!decompile_many::placed(found, std::nullopt).at(0).out);
});

CB_TEST("engine.decompile_many.decompiles_each_once_and_goes_on_after_one_that_fails", [] {
    const stdfs::path worker = beside_the_tests("cb_lane_worker");
    if (!stdfs::exists(worker)) throw cb::testing::Skipped("needs cb_lane_worker beside the tests");
    const fs::ScopedTempDir dir("cb-many");
    const fs::ScopedEnv state("CB_STATE", fs::to_text(dir.path() / "state")), knowledge("CB_KNOWLEDGE_DB", fs::to_text(dir.path() / "kb.sqlite"));
    const stdfs::path in = dir.path() / "in", out = dir.path() / "out";
    make_programs(in);
    std::vector<stdfs::path> programs = decompile_many::programs_in(in);
    programs.push_back(in / "b" / "notes.txt");   // (given by hand: it cannot be decompiled, and says so)
    std::vector<std::string> said;
    const decompile_many::Summary made = decompile_many::run(checkout_config(), jobs::WorkerLauncher(worker), decompile_many::placed(programs, out), {.at_once = 2},
                                                             [&](std::string_view line) { said.emplace_back(line); });
    if (made.done != 3)
        for (const std::string& line : said) cb::err("{}\n", line);   // (why)
    CB_CHECK_EQ(made.done, 3u);
    CB_CHECK_EQ(made.copies, 1u);
    CB_CHECK_EQ(made.failed, 1u);
    CB_CHECK_EQ(said.size(), 4u);
    CB_CHECK(std::any_of(said.begin(), said.end(), [](const std::string& s) { return s.find("notes.txt: ") == 0 && s.find("not an executable") != std::string::npos; }));
    const std::string one = fs::read_text(out / "a" / "one.com.c");
    CB_CHECK(one.find("0x41") != std::string::npos || one.find("'A'") != std::string::npos);
    CB_CHECK(one == fs::read_text(out / "b" / "one.com.c"));
    CB_CHECK(one != fs::read_text(out / "b" / "two.com.c"));
});

CB_TEST("engine.decompile_many.programs_seen_for_the_first_time_lend_each_other_no_names", [] {
    const std::vector<decompile_many::Item> items = decompile_many::placed({"a/one.dll", "a/two.dll", "a/unread.dll"}, std::nullopt);
    const auto hash = [](const stdfs::path& p) { return p.filename() == "unread.dll" ? std::nullopt : std::optional(fs::to_text(p.stem())); };
    CB_CHECK(decompile_many::new_among(items, hash, [](const std::string& h) { return h == "one"; }) == std::vector<std::string>{"two"});
});

CB_TEST("engine.decompile_many.says_so_when_no_worker_can_do_the_work", [] {
    const stdfs::path other = beside_the_tests("cb_worker_probe");   // (a worker program that does not know this kind of work)
    if (!stdfs::exists(other)) throw cb::testing::Skipped("needs cb_worker_probe beside the tests");
    const fs::ScopedTempDir dir("cb-many");
    make_programs(dir.path() / "in");
    std::size_t said = 0;
    const decompile_many::Summary made =
        decompile_many::run(checkout_config(), jobs::WorkerLauncher(other), decompile_many::placed(decompile_many::programs_in(dir.path() / "in"), dir.path() / "out"),
                            {.at_once = 1}, [&](std::string_view) { ++said; });
    CB_CHECK_EQ(made.done, 0u);
    CB_CHECK_EQ(made.failed, 3u);
    CB_CHECK_EQ(said, 3u);
});
