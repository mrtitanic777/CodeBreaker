// Tests of the updater (update.hpp): what a release says, and a package put in place of an installation.
#include "app/update.hpp"

#include "core/crypto.hpp"
#include "core/sys.hpp"
#include "core/env.hpp"
#include "core/fs.hpp"
#include "core/testing.hpp"
#include "formats/zip.hpp"

namespace cb::app::update {
namespace {

namespace stdfs = std::filesystem;

std::string ut_answer(const std::string& version, const std::string& digest = std::string(64, 'a')) {
    const std::string base = "https://github.com/mrtitanic777/CodeBreaker/releases/download/v" + version + "/CodeBreaker-" + version;
    const auto asset = [&](const char* kind, int size) {
        return "{\"name\":\"CodeBreaker-" + version + kind + ".zip\",\"size\":" + std::to_string(size) + ",\"digest\":\"sha256:" + digest + "\",\"browser_download_url\":\"" + base + kind + ".zip\"}";
    };
    return "{\"tag_name\":\"v" + version + "\",\"html_url\":\"https://github.com/mrtitanic777/CodeBreaker/releases/tag/v" + version +
           "\",\"body\":\"## What's new in " + version + "\\r\\n\\r\\n- Faster\\r\\n\",\"assets\":[" + asset("", 7) + "," + asset("-linux-x64", 6) + "," + asset("-win64", 5) +
           ",{\"name\":\"" + program_name() + "\",\"size\":4,\"digest\":\"sha256:" + digest + "\",\"browser_download_url\":\"https://github.com/mrtitanic777/CodeBreaker/releases/download/v" + version + "/" +
           program_name() + "\"}]}";
}

// An installation of one version, as a package unpacks to, with its list.
struct UtWorld {
    fs::ScopedTempDir dir{"cb_update"};
    stdfs::path top = dir.path() / "CodeBreaker-4.0.0-win64";
    Installation here{top, top, Layout::Package, {}};

    UtWorld() {
        put("bin/CodeBreaker.exe", "old program");
        put("bin/Formats.Old.dll", "old driver");
        put("config/words.json", "old words");
        put("config/same.json", "same");
        put("docs/gone/page.md", "a page");
        (void)write_list(top);
        put("settings.json", "mine");
        put("work/kept.bin", "mine too");
    }
    void put(const std::string& name, const std::string& text) const {
        const stdfs::path file = top / fs::from_text(name);
        fs::make_dirs(file.parent_path());
        fs::write_file(file, as_bytes(text));
    }
    std::string text(const std::string& name) const {
        std::error_code ec;
        const stdfs::path file = top / fs::from_text(name);
        return stdfs::is_regular_file(file, ec) ? std::string(as_text(fs::read_file(file))) : std::string("(none)");
    }
    stdfs::path package(const std::vector<std::pair<std::string, std::string>>& files) const {
        formats::ZipWriter zip;
        zip.add("CodeBreaker-4.1.0-win64/", {});
        for (const auto& [name, content] : files) zip.add("CodeBreaker-4.1.0-win64/" + name, as_bytes(content));
        const stdfs::path file = dir.path() / "new.zip";
        fs::write_file(file, zip.finish());
        return file;
    }
    stdfs::path next() const {
        return package({{"bin/CodeBreaker.exe", "new program"}, {"bin/Formats.New.dll", "new driver"}, {"config/words.json", "new words"}, {"config/same.json", "same"}, {"installed-files.txt", "the new list"}});
    }
};

CB_TEST("app.update.versions_are_compared_by_their_numbers", [] {
    CB_CHECK(newer("4.1.0", "4.0.0") && newer("4.10.0", "4.9.2") && newer("v5.0", "4.9.9") && newer("4.0.0.1", "4.0.0"));
    CB_CHECK(!newer("4.0.0", "4.0.0") && !newer("4.0", "4.0.0") && !newer("3.9.9", "4.0.0"));
    CB_CHECK(!newer("nightly", "4.0.0") && !newer("4.1.0-beta", "4.0.0") && !newer("", "4.0.0") && !newer("5.", "4.0.0"));
});

CB_TEST("app.update.the_notes_are_the_whats_new_part_without_its_markdown", [] {
    const std::vector<std::string> notes = plain_notes(
        "<div>\n### Turn programs back\n</div>\n## Get started\n1. Unzip\n## What's new in 4.1.0\n\nIt is **faster**.\n\n| Area | What changed |\n|---|---|\n| **Window** | Reads `a.dll` & "
        "[more](https://example.org) |\n| Checks | a \\| b |\n- One <b>item</b>\n\n<details>\n<summary>Known problems</summary>\n- Not news\n</details>\n## Other\n- no\n");
    CB_CHECK(notes == (std::vector<std::string>{"It is faster.", "Window: Reads a.dll & more", "Checks: a | b", "One item"}));
    CB_CHECK(plain_notes("## Fixes\n- a\n").empty());
});

CB_TEST("app.update.a_release_gives_the_package_for_the_installation", [] {
    const Release zip = read_release(ut_answer("4.1.0"), Layout::Package);
    CB_CHECK_EQ(zip.version, "4.1.0");
    CB_CHECK(zip.url.ends_with("CodeBreaker-4.1.0-win64.zip") && zip.size == 5 && zip.sha256 == std::string(64, 'a'));
    CB_CHECK(zip.notes == std::vector<std::string>{"Faster"});
    CB_CHECK(read_release(ut_answer("4.1.0"), Layout::Usb).url.ends_with("CodeBreaker-4.1.0.zip"));
    CB_CHECK(read_release(ut_answer("4.1.0"), Layout::Linux).url.ends_with("CodeBreaker-4.1.0-linux-x64.zip"));
    CB_CHECK(read_release(ut_answer("4.1.0"), Layout::Checkout).url.empty());
    CB_CHECK(read_release(ut_answer("4.1.0", "short"), Layout::Package).url.empty());   // nothing to check it by: not offered
    std::string elsewhere = ut_answer("4.1.0");
    for (std::size_t at; (at = elsewhere.find("releases/download")) != std::string::npos;) elsewhere.replace(at, 17, "somewhere/else");
    CB_CHECK(read_release(elsewhere, Layout::Package).url.empty());
    CB_CHECK_THROWS_AS(UpdateError, read_release("{\"message\":\"Not Found\"}", Layout::Package));
    CB_CHECK_THROWS_AS(UpdateError, read_release("<html>", Layout::Package));
});

CB_TEST("app.update.the_installation_is_told_by_where_the_program_is", [] {
    UtWorld w;
    CB_CHECK(installation_at(w.top, w.top / "bin" / "CodeBreaker.exe").layout == Layout::Package);
    CB_CHECK(installation_at(w.top, w.top / "build" / "CodeBreaker.exe").layout == Layout::Checkout);
    CB_CHECK(installation_at(w.top, w.top / "bin" / "codebreaker").layout == Layout::Linux);
    CB_CHECK(installation_at(w.top, w.top / "build" / "codebreaker").layout == Layout::Checkout);
    w.put(".git", "gitdir: x");
    CB_CHECK(installation_at(w.top, w.top / "bin" / "CodeBreaker.exe").layout == Layout::Checkout);
    const stdfs::path stick = w.dir.path() / "stick";
    fs::make_dirs(stick / "CodeBreaker" / "win32");
    fs::write_file(stick / "CodeBreaker.exe", {});
    const Installation usb = installation_at(stick / "CodeBreaker", stick / "CodeBreaker" / "win32" / "CodeBreaker.exe");
    CB_CHECK(usb.layout == Layout::Usb && fs::same_path(usb.top, stick));
});

CB_TEST("app.update.a_package_replaces_adds_and_removes_and_leaves_the_persons_files", [] {
    UtWorld w;
    const Installed done = install_package(w.here, w.next(), "4.1.0");
    CB_CHECK_EQ(w.text("bin/CodeBreaker.exe"), "new program");
    CB_CHECK_EQ(w.text("bin/Formats.New.dll"), "new driver");
    CB_CHECK_EQ(w.text("bin/Formats.Old.dll"), "(none)");
    CB_CHECK_EQ(w.text("config/words.json"), "new words");
    CB_CHECK_EQ(w.text("config/same.json"), "same");
    CB_CHECK_EQ(w.text("installed-files.txt"), "the new list");
    CB_CHECK_EQ(w.text("settings.json"), "mine");
    CB_CHECK_EQ(w.text("work/kept.bin"), "mine too");
    CB_CHECK(!stdfs::exists(w.top / "docs"));   // (emptied)
    CB_CHECK(!stdfs::exists(w.top / ".update") && !done.kept);
    CB_CHECK_EQ(done.files, 6u);
});

CB_TEST("app.update.a_linux_package_is_put_in_place_with_its_programs_marked", [] {
    UtWorld w;
    w.put("bin/codebreaker", "old program");
    const Installation here{w.top, w.top, Layout::Linux, {}};
    CB_CHECK_THROWS_AS(UpdateError, install_package(here, w.next(), "4.1.0"));   // (Windows' package)
    CB_CHECK_EQ(w.text("bin/codebreaker"), "old program");
    (void)install_package(here, w.package({{"bin/codebreaker", "\x7F" "ELF new"}, {"install.sh", "#!/bin/sh\n"}, {"config/words.json", "new words"}, {"installed-files.txt", "the new list"}}), "4.1.0");
    CB_CHECK_EQ(w.text("bin/codebreaker"), "\x7F" "ELF new");
    CB_CHECK_EQ(w.text("settings.json"), "mine");
    const auto starts = [&](const char* name) { return (stdfs::status(w.top / name).permissions() & stdfs::perms::owner_exec) != stdfs::perms::none; };
    CB_CHECK(sys::kWindows || (starts("bin/codebreaker") && starts("install.sh")));   // (Windows goes by the name)
});

CB_TEST("app.update.a_file_the_person_changed_is_kept", [] {
    UtWorld w;
    w.put("config/words.json", "my words");
    w.put("docs/gone/page.md", "my page");
    const Installed done = install_package(w.here, w.next(), "4.1.0");
    CB_CHECK_EQ(w.text("config/words.json"), "new words");
    CB_CHECK(done.kept && as_text(fs::read_file(*done.kept / "config" / "words.json")) == "my words");
    CB_CHECK_EQ(w.text("docs/gone/page.md"), "my page");   // (the new version has none: it stays where it is)
});

CB_TEST("app.update.what_cannot_be_installed_changes_nothing", [] {
    UtWorld w;
    CB_CHECK_THROWS_AS(UpdateError, install_package(w.here, w.package({{"readme.txt", "x"}}), "4.1.0"));
    CB_CHECK_THROWS_AS(UpdateError, install_package(w.here, w.package({{"bin/CodeBreaker.exe", "new"}, {"../../out.txt", "x"}}), "4.1.0"));
    CB_CHECK(!stdfs::exists(w.dir.path().parent_path() / "out.txt") && !stdfs::exists(w.dir.path() / "out.txt"));
    CB_CHECK_THROWS_AS(UpdateStopped, install_package(w.here, w.next(), "4.1.0", [](const Report& r) { return r.stage != Stage::Installing; }));
    CB_CHECK_THROWS_AS(UpdateError, install_package(Installation{w.top, w.top, Layout::Checkout, {}}, w.next(), "4.1.0"));
    CB_CHECK_EQ(w.text("bin/CodeBreaker.exe"), "old program");
    CB_CHECK_EQ(w.text("bin/Formats.New.dll"), "(none)");
    CB_CHECK(!stdfs::exists(w.top / ".update"));
});

// The CodeBreaker that is one file: the new one takes its place, what is beside it stays, and the old one goes at the next start.
CB_TEST("app.update.one_file_changes_places_with_the_new_one", [] {
    const fs::ScopedTempDir dir{"cb_update_one"};
    const stdfs::path program = dir.path() / "CodeBreaker.exe", fresh = dir.path() / "CodeBreaker.exe.new", old = dir.path() / "CodeBreaker.exe.old";
    const Installation here{dir.path(), dir.path() / "home", Layout::One, program};
    fs::make_dirs(here.root);
    fs::write_text(program, "old program");
    fs::write_text(dir.path() / "mine.txt", "mine");
    CB_CHECK_THROWS_AS(UpdateError, install_program(here, fresh));   // (there is none: the old one is back)
    CB_CHECK_EQ(fs::read_text(program), "old program");
    fs::write_text(fresh, "new program");
    CB_CHECK_EQ(install_program(here, fresh).files, 1u);
    CB_CHECK_EQ(fs::read_text(program), "new program");
    CB_CHECK_EQ(fs::read_text(old), "old program");
    CB_CHECK(!stdfs::exists(fresh));
    fs::write_text(fresh, "half of a download");
    tidy(here);
    CB_CHECK(!stdfs::exists(old) && !stdfs::exists(fresh));
    CB_CHECK_EQ(fs::read_text(program), "new program");
    CB_CHECK_EQ(fs::read_text(dir.path() / "mine.txt"), "mine");
    CB_CHECK(read_release(ut_answer("4.1.0"), Layout::One).url.ends_with("/v4.1.0/" + program_name()));
});

// A folder where the new version has a file: the move into its place fails in the middle.
CB_TEST("app.update.what_the_older_form_left_behind_goes_at_the_next_start", [] {
    const fs::ScopedTempDir dir("cb-update");
    const Installation here{dir.path() / "bin", dir.path(), Layout::One, dir.path() / "bin" / "CodeBreaker.exe"};
    const stdfs::path work = dir.path() / ".update";
    fs::write_text(here.program, "the new one");
    fs::write_text(work / "old" / "bin" / "CodeBreaker.exe", "the old one");
    fs::write_text(work / "plan.txt", "replace\tbin/CodeBreaker.exe\n");
    tidy(here);   // (not finished: the old files are all there is of them)
    CB_CHECK(stdfs::exists(work / "old" / "bin" / "CodeBreaker.exe"));
    fs::write_text(work / "done", "done\n");
    tidy(here);
    CB_CHECK(!stdfs::exists(work));
    CB_CHECK_EQ(fs::read_text(here.program), "the new one");
});

CB_TEST("app.update.a_move_that_fails_puts_everything_back", [] {
    UtWorld w;
    w.put("bin/Formats.New.dll/in the way", "x");
    CB_CHECK_THROWS_AS(UpdateError, install_package(w.here, w.next(), "4.1.0"));
    CB_CHECK_EQ(w.text("bin/CodeBreaker.exe"), "old program");
    CB_CHECK_EQ(w.text("bin/Formats.Old.dll"), "old driver");
    CB_CHECK_EQ(w.text("config/words.json"), "old words");
    CB_CHECK_EQ(w.text("docs/gone/page.md"), "a page");
    CB_CHECK(!stdfs::exists(w.top / ".update"));
});

// The computer stopped after two of four moves: the next start takes them back. With `done` written, it only clears up.
CB_TEST("app.update.an_update_cut_short_is_taken_back_at_the_next_start", [] {
    UtWorld w;
    w.put(".update/plan.txt", "replace\tconfig/words.json\nadd\tbin/Formats.New.dll\nremove\tbin/Formats.Old.dll\nreplace\tbin/CodeBreaker.exe\n");
    w.put(".update/old/config/words.json", "old words");
    w.put("config/words.json", "new words");
    w.put("bin/Formats.New.dll", "new driver");
    w.put(".update/new/bin/CodeBreaker.exe", "new program");
    tidy(w.here);
    CB_CHECK_EQ(w.text("config/words.json"), "old words");
    CB_CHECK_EQ(w.text("bin/Formats.New.dll"), "(none)");
    CB_CHECK_EQ(w.text("bin/Formats.Old.dll"), "old driver");
    CB_CHECK_EQ(w.text("bin/CodeBreaker.exe"), "old program");
    CB_CHECK(!stdfs::exists(w.top / ".update"));

    w.put(".update/plan.txt", "replace\tconfig/words.json\n");
    w.put(".update/old/config/words.json", "older words");
    w.put(".update/done", "done\n");
    tidy(w.here);
    CB_CHECK_EQ(w.text("config/words.json"), "old words");
    CB_CHECK(!stdfs::exists(w.top / ".update"));
});

CB_TEST("app.update.the_list_names_every_file_with_its_sha256", [] {
    UtWorld w;
    const std::string list = w.text("installed-files.txt");
    CB_CHECK(list.find(crypto::to_hex(crypto::sha256(as_bytes(std::string_view("old program")))) + "  bin/CodeBreaker.exe\n") != std::string::npos);
    CB_CHECK(list.find("installed-files.txt") == std::string::npos);
});

}  // namespace
}  // namespace cb::app::update
