// Tests of core/parts.hpp in a program without parts, and of where the one program keeps its things. (What is inside the one program is tested on it:
// shells/CodeBreaker.One/tests.)
#include "core/parts.hpp"

#include "core/fs.hpp"
#include "core/testing.hpp"
#include "core/text.hpp"

namespace {

namespace fs = cb::fs;
namespace parts = cb::parts;

}  // namespace

CB_TEST("core.parts.a_program_of_the_other_form_has_none", [] {
    CB_CHECK(parts::names().empty());
    CB_CHECK(!parts::has("Core.dll"));
    CB_CHECK(!parts::is_inside(fs::executable_path().parent_path() / "Core.dll"));
    CB_CHECK(parts::is_there(fs::executable_path()));
    CB_CHECK(!parts::is_there(fs::executable_path().parent_path() / "no such part.dll"));
    CB_CHECK(parts::home().folder.empty());
    CB_CHECK(fs::read_text(parts::licenses()).find("Apache") != std::string::npos);   // (the tests run in a checkout: its NOTICE)
});

CB_TEST("core.parts.its_home_is_beside_it_only_when_it_was_put_there", [] {
    const fs::ScopedTempDir dir("cb-parts");
    const std::filesystem::path program = dir.path() / "CodeBreaker.exe", users = dir.path() / "user";
    std::filesystem::create_directory(users);
    const fs::ScopedEnv data("LOCALAPPDATA", fs::to_text(users)), linux_data("XDG_DATA_HOME", fs::to_text(users));
    const parts::Home of_the_user = parts::home_of(program);
    CB_CHECK_EQ(cb::text::lower(fs::to_text(of_the_user.folder.filename())), "codebreaker");
    CB_CHECK(of_the_user.folder.parent_path() == users);
    CB_CHECK(!of_the_user.travels);

    std::filesystem::create_directory(dir.path() / "CodeBreaker data");
    CB_CHECK(parts::home_of(program).folder == dir.path() / "CodeBreaker data");
    CB_CHECK(parts::home_of(program).travels);

    // an update of CodeBreaker 4.0 put it into that one's folder: the settings there stay in use, and it does not travel for it
    for (const char* const place : {"bin", "win64", "win32"}) {
        const std::filesystem::path older = dir.path() / "older" / place, updated = older / "CodeBreaker.exe";
        std::filesystem::create_directories(older);
        std::filesystem::remove(older.parent_path() / "installed-files.txt");
        CB_CHECK(parts::home_of(updated).folder == of_the_user.folder);
        fs::write_text(older.parent_path() / "installed-files.txt", "");
        CB_CHECK(parts::home_of(updated).folder == older.parent_path());
        CB_CHECK(!parts::home_of(updated).travels);
    }

    fs::write_text(dir.path() / "settings.json", "{}");
    CB_CHECK(parts::home_of(program).folder == dir.path());
});
