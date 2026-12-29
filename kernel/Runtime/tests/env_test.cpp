#include "core/env.hpp"

#include <algorithm>
#include <filesystem>
#include <map>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "core/fs.hpp"
#include "core/testing.hpp"
#include "core/text.hpp"
#include "core/ascii.hpp"

using namespace cb;

namespace {

namespace stdfs = std::filesystem;

// ---- the source files the scans read ------------------------------------------------------------------------------------------------

struct EnvTestSource {
    std::string path;   // relative to src/, with '/'
    std::string text;
};

bool env_test_skipped_folder(const std::string& name) {
    return name == "third_party" || name == "testdata" || name == ".git" || name == "node_modules";
}

bool env_test_source_extension(const stdfs::path& p) {
    const std::string e = p.extension().string();
    return e == ".cpp" || e == ".hpp" || e == ".cc" || e == ".h" || e == ".inc";
}

// Every C++ file under src/, read once. The table itself, its test and its implementation are left out: they name every variable.
const std::vector<EnvTestSource>& env_test_sources() {
    static const std::vector<EnvTestSource> all = [] {
        std::vector<EnvTestSource> out;
        std::error_code ec;
        for (const stdfs::path& root : testing::migrated_source_roots())   // (Migration: the old src/ is in the components)
        for (stdfs::recursive_directory_iterator it(root, ec), end; it != end; it.increment(ec)) {
            if (ec) break;
            const stdfs::path& p = it->path();
            if (it->is_directory(ec)) {
                if (env_test_skipped_folder(p.filename().string())) it.disable_recursion_pending();
                continue;
            }
            if (!it->is_regular_file(ec) || !env_test_source_extension(p)) continue;
            const std::string relative = testing::migrated_area_relative(p);
            if (relative == "core/env_table.inc" || relative == "core/env_test.cpp" || relative == "core/env.cpp" || relative == "core/env.hpp") continue;
            std::string content;
            try {
                content = fs::read_text(p);
            } catch (const std::exception&) {
                continue;   // (a file another session is moving right now)
            }
            out.push_back({relative, std::move(content)});
        }
        return out;
    }();
    return all;
}

#ifdef _WIN32
constexpr char kEnvTestSeparator = ';';
#else
constexpr char kEnvTestSeparator = ':';
#endif

using cb::text::is_word;

// The programs that read the environment themselves, because they must stand without CodeBreaker's libraries (they are built on their
// own, or run where the libraries are not) -- or that write programs which read it. Anything else goes through core/env.hpp.
const std::map<std::string, std::string>& env_test_own_readers() {
    static const std::map<std::string, std::string> files = {
        {"app/Windows/allocator_main.cpp", "the allocator test program: no libraries"},
        {"app/Windows/allocator32_main.cpp", "the 32-bit program's allocator: it runs before anything else, and may not allocate"},
        {"app/Windows/exe_gate_main.cpp", "the exe gate: dependency-free so it can test the built program"},
        {"app/Windows/memcap_main.cpp", "the memory-cap helper program: no libraries"},
        {"build/swift_program.cpp", "only the name of a function that the Swift programs it makes import"},
        {"decompile/engine/decompiler.cc", "the decompiler engine's own program"},
        {"decompile/engine/governor.cc", "the decompiler engine: its limits"},
        {"decompile/engine/session.cc", "the decompiler engine: its debugging switches"},
        {"decompile/engine/pcode_emulator.cc", "the decompiler engine's own program"},
        {"decompile/engine/sleigh_asmcheck.cc", "the decompiler engine's own program"},
        {"decompile/engine/sleigh_assembler.cc", "the decompiler engine's own program"},
        {"formats/xex/src/compress/lzx.cpp", "the XEX engine library, built without CodeBreaker's core"},
        {"formats/xex/src/patch.cpp", "the XEX engine library, built without CodeBreaker's core"},
        {"decompile/c_text_dos_test.cpp", "C text that calls getenv, the program under test"},
        {"java/backends/c_java_program.cpp", "writes a C program that reads JRT_MAIN"},
        {"l2/backends/cpp17_tree/java.cpp", "writes a C++ program that reads JRT_MAIN"},
        {"l2/backends/cpp17_tree/native.cpp", "names the C library's getenv for the translated programs"},
        {"l2/backends/cpp17_tree/python.cpp", "translates Python's os.getenv"},
        {"translate/frontends/python/infer_expr.cpp", "reads Python's os.environ in the programs it translates"},
        {"core/fs.cpp", "the implementation of fs::get_env and ScopedEnv"},
        {"core/fs_win.cpp", "the implementation of fs::get_env"},
        {"core/fs_posix.cpp", "the implementation of fs::get_env"},
        {"core/fs.hpp", "the declaration of fs::get_env"},
        {"core/fs_test.cpp", "tests fs::get_env"},
    };
    return files;
}

// The files in the list above whose mentions of getenv are text they write, not reads of their own.
bool env_test_writes_text(const std::string& relative) { return relative.starts_with("translate/") || relative == "decompile/c_text_dos_test.cpp"; }

bool env_test_is_runtime_file(const std::string& relative) { return relative.starts_with("xbox360/runtime/"); }

// Names that look like variables ("CB_...") but are not read from the environment by CodeBreaker: C macros, and the variables tests only
// set (for a child program, or to check that a setting beats nothing).
bool env_test_not_a_variable(std::string_view name) {
    static const std::set<std::string, std::less<>> names = {
        "CB_API", "CB_OK", "CB_A",
        // set by tests, for the programs they start or to prove how a value travels
        "CB_JUDGE_OPTIONS_INIT", "CB_PROC_TEST", "CB_PROC_REMOVED", "CB_VERIFY_A", "CB_VERIFY_B", "CB_VERIFY_PROBE", "CB_XENON_TEST", "CB_XENON_EQ",
        "CB_TARGET_EMPTY",
        // read by the Swift programs CodeBreaker makes (they count what they leave in memory)
        "CB_SWIFT_LEAKS",
        // settings of settings.json, which CB_<SETTING> overrides (env::family("CB_", key)); tests set them
        "CB_TARGET", "CB_WORKERS", "CB_REFERENCE", "CB_STRUCT_RECOVERY", "CB_WIN95_BOOT", "CB_WIN95_SETUP_ISO", "CB_CONVERTED", "CB_CACHE_MAX_GB",
        "CB_BUILD_CACHE", "CB_BUILD_CACHE_MAX_GB", "CB_SOURCES",
    };
    return names.contains(name) || name.starts_with("CB_ERROR_");
}

// Every "CB_NAME" in a string literal of the sources, with the file.
std::vector<std::pair<std::string, std::string>> env_test_cb_literals() {
    std::vector<std::pair<std::string, std::string>> out;
    for (const EnvTestSource& f : env_test_sources()) {
        const std::string& t = f.text;
        for (std::size_t at = t.find("\"CB_"); at != std::string::npos; at = t.find("\"CB_", at + 1)) {
            std::size_t end = at + 1;
            while (end < t.size() && is_word(t[end])) ++end;
            if (end < t.size() && (t[end] == '"' || t[end] == '\\')) out.emplace_back(t.substr(at + 1, end - at - 1), f.path);
        }
        // names that do not begin with CB_ but are handed to a reading call as a literal: env::get("WT_DATA_ROOT"), env("FAKE_QEMU_LOG")
        for (const std::string_view call : {"env::get(\"", "env::is_set(\"", "env::flag(\"", "env::text(\"", "env::path(\"", "env::number(\"",
                                            "env::decimal(\"", "env::list(\"", "env::inherited(\"", "env(\""}) {
            for (std::size_t at = t.find(call); at != std::string::npos; at = t.find(call, at + 1)) {
                if (at > 0 && (is_word(t[at - 1]) || (t[at - 1] >= 'a' && t[at - 1] <= 'z'))) continue;   // (getenv(", a longer name)
                const std::size_t start = at + call.size();
                std::size_t end = start;
                while (end < t.size() && is_word(t[end])) ++end;
                if (end > start && end < t.size() && t[end] == '"' && t.compare(start, 3, "CB_") != 0) out.emplace_back(t.substr(start, end - start), f.path);
            }
        }
    }
    return out;
}

bool env_test_known(std::string_view name) {
    if (env::find(name) != nullptr) return true;
    if (name.ends_with('_')) {   // a family's prefix: "CB_KIT_", "CB_"
        const std::string row = std::string(name) + "*";
        for (const env::Variable& v : env::variables())
            if (v.name == row) return true;
    }
    return false;
}

}  // namespace

CB_TEST("core.env.the_table_is_well_formed", [] {
    std::set<std::string_view> seen;
    CB_CHECK(env::variables().size() > 300);
    for (const env::Variable& v : env::variables()) {
        CB_CHECK(!v.name.empty());
        CB_CHECK(seen.insert(v.name).second);   // (no name twice)
        CB_CHECK(!v.meaning.empty());
        CB_CHECK(v.meaning.find('\n') == std::string_view::npos);
        CB_CHECK(v.meaning.size() < 200);
        CB_CHECK(!v.reader.empty());
        for (const char c : v.name) CB_CHECK(is_word(c) || c == '*' || c == '(' || c == ')');
        if (v.name.ends_with('*')) CB_CHECK(v.name.starts_with("CB_"));   // (family rows)
        if (v.effect == env::Effect::test) CB_CHECK(v.reader == "tests" || v.reader == "runtime");
    }
    CB_CHECK(env::find("CB_PCODE_EMU") != nullptr);
    CB_CHECK(env::find("CB_KIT_MSC300") != nullptr);   // (a family member)
    CB_CHECK(env::find("CB_NO_SUCH_THING") == nullptr);
    CB_CHECK(env::find("CB_STATE") != nullptr);
});

CB_TEST("core.env.results_changing_variables_come_first", [] {
    const auto rows = env::variables();
    CB_CHECK(rows.front().effect == env::Effect::results);
    std::size_t results = 0;
    for (const env::Variable& v : rows) results += v.effect == env::Effect::results;
    CB_CHECK(results > 40);
    for (std::size_t i = 1; i < rows.size(); ++i) CB_CHECK(rows[i - 1].effect <= rows[i].effect);
    CB_CHECK(env::find("CB_PCODE_EMU")->effect == env::Effect::results);   // (the one that changes results and used to be documented nowhere)
    const std::string help = env::help_text();
    CB_CHECK(help.find("These change the results") < help.find("These say where something is"));
    CB_CHECK(help.find("These say where something is") < help.find("These only add output"));
    CB_CHECK(help.find("CB_PCODE_EMU") != std::string::npos);
    CB_CHECK(help.find("CB_KIT_<NAME>") != std::string::npos);
    CB_CHECK(help.find("CB_<SETTING>") != std::string::npos);
});

CB_TEST("core.env.an_on_off_switch_follows_one_rule", [] {
    fs::ScopedEnv unset("CB_TEST_ENV_VAR", std::nullopt);
    CB_CHECK(!env::flag("CB_TEST_ENV_VAR"));
    CB_CHECK(env::flag("CB_TEST_ENV_VAR", true));   // (not set: the default)
    for (const char* off : {"0", "false", "FALSE", "No", "off", "OFF", "none", " 0 ", "False"}) {
        fs::ScopedEnv v("CB_TEST_ENV_VAR", off);
        CB_CHECK(!env::flag("CB_TEST_ENV_VAR"));
        CB_CHECK(!env::flag("CB_TEST_ENV_VAR", true));   // (set to off beats an on default)
        CB_CHECK(env::is_off(off));
    }
    for (const char* on : {"1", "true", "TRUE", "yes", "on", "2", "anything", "C:/some/folder"}) {
        fs::ScopedEnv v("CB_TEST_ENV_VAR", on);
        CB_CHECK(env::flag("CB_TEST_ENV_VAR"));
        CB_CHECK(env::flag("CB_TEST_ENV_VAR", true));
        CB_CHECK(env::is_on(on));
    }
    fs::ScopedEnv empty("CB_TEST_ENV_VAR", "");   // (set to nothing is not set)
    CB_CHECK(!env::flag("CB_TEST_ENV_VAR"));
    CB_CHECK(env::flag("CB_TEST_ENV_VAR", true));
    CB_CHECK(!env::is_set("CB_TEST_ENV_VAR"));
    CB_CHECK(!env::is_on(""));
});

CB_TEST("core.env.the_other_kinds_read_what_is_set", [] {
    {
        fs::ScopedEnv unset("CB_TEST_ENV_VAR", std::nullopt);
        CB_CHECK(!env::get("CB_TEST_ENV_VAR").has_value());
        CB_CHECK_EQ(env::text("CB_TEST_ENV_VAR", "dflt"), "dflt");
        CB_CHECK(!env::path("CB_TEST_ENV_VAR").has_value());
        CB_CHECK(!env::number("CB_TEST_ENV_VAR").has_value());
        CB_CHECK(!env::decimal("CB_TEST_ENV_VAR").has_value());
        CB_CHECK(env::list("CB_TEST_ENV_VAR").empty());
    }
    {
        fs::ScopedEnv v("CB_TEST_ENV_VAR", "  \"C:/a b/c\"  ");
        CB_CHECK_EQ(env::get("CB_TEST_ENV_VAR").value_or(""), "  \"C:/a b/c\"  ");
        CB_CHECK_EQ(fs::to_text(*env::path("CB_TEST_ENV_VAR")), "C:/a b/c");
        CB_CHECK(env::is_set("CB_TEST_ENV_VAR"));
    }
    {
        fs::ScopedEnv v("CB_TEST_ENV_VAR", " 42 ");
        CB_CHECK_EQ(*env::number("CB_TEST_ENV_VAR"), 42);
        CB_CHECK_EQ(*env::decimal("CB_TEST_ENV_VAR"), 42.0);
    }
    {
        fs::ScopedEnv v("CB_TEST_ENV_VAR", "2.5");
        CB_CHECK(!env::number("CB_TEST_ENV_VAR").has_value());   // (not a whole number)
        CB_CHECK_EQ(*env::decimal("CB_TEST_ENV_VAR"), 2.5);
    }
    {
        fs::ScopedEnv v("CB_TEST_ENV_VAR", "twelve");
        CB_CHECK(!env::number("CB_TEST_ENV_VAR").has_value());
        CB_CHECK_EQ(env::text("CB_TEST_ENV_VAR"), "twelve");
    }
    const std::string sep(1, kEnvTestSeparator);
    fs::ScopedEnv v("CB_TEST_ENV_VAR", "a" + sep + sep + " b " + sep + "c");
    const std::vector<std::string> items = env::list("CB_TEST_ENV_VAR");
    CB_CHECK_EQ(items.size(), std::size_t{3});
    CB_CHECK(items.size() == 3 && items[0] == "a" && items[1] == "b" && items[2] == "c");
});

CB_TEST("core.env.a_family_variable_is_read_by_prefix_and_name", [] {
    fs::ScopedEnv kit("CB_KIT_ENV_TEST", "C:/kit");
    CB_CHECK_EQ(env::family("CB_KIT_", "ENV_TEST").value_or(""), "C:/kit");
    CB_CHECK(!env::family("CB_KIT_", "ENV_TEST_NOT_SET").has_value());
    CB_CHECK_EQ(env::get("CB_KIT_ENV_TEST").value_or(""), "C:/kit");   // (a member of a prefix family is a listed name)
});

// ---- the scans: what the sources read against what the table says ----------------------------------------------------------------------

CB_TEST("core.env.every_name_in_the_sources_is_in_the_table", [] {
    std::vector<std::string> unlisted;
    std::set<std::string> done;
    for (const auto& [name, file] : env_test_cb_literals()) {
        if (env_test_known(name) || env_test_not_a_variable(name)) continue;
        if (done.insert(name).second) unlisted.push_back(name + " (" + file + ")");
    }
    for (const std::string& u : unlisted) CB_CHECK_EQ(u, "listed");   // (prints the names)
    CB_CHECK(unlisted.empty());
});

CB_TEST("core.env.only_the_standalone_programs_read_the_environment_themselves", [] {
    // `getenv(`, `GetEnvironmentVariable` and `fs::get_env(` belong to env.cpp and to the programs that stand alone (the list above);
    // everything else asks core/env.hpp, so the on/off rule and the table are the same everywhere.
    std::vector<std::string> bad;
    std::vector<std::string> unlisted;
    for (const EnvTestSource& f : env_test_sources()) {
        const bool own = env_test_own_readers().contains(f.path) || env_test_is_runtime_file(f.path);
        const std::string& t = f.text;
        for (const std::string_view call : {std::string_view("getenv("), std::string_view("getenv_s("), std::string_view("GetEnvironmentVariable"), std::string_view("get_env(")}) {
            for (std::size_t at = t.find(call); at != std::string::npos; at = t.find(call, at + 1)) {
                if (at > 0 && (is_word(t[at - 1]) || t[at - 1] == '.')) continue;   // (a longer name that ends in it: pp_getenv, host.getenv)
                if (!own) {
                    bad.push_back(f.path);
                    break;
                }
                if (env_test_writes_text(f.path)) continue;
                // the name it reads, when written in the call: the first quoted word before the end of the statement
                const std::size_t stop = std::min(t.find(';', at), at + 160);
                const std::size_t q = t.find('"', at);
                if (q != std::string::npos && q < stop) {
                    std::size_t end = q + 1;
                    while (end < t.size() && (is_word(t[end]) || t[end] == '(' || t[end] == ')')) ++end;
                    const std::string name = t.substr(q + 1, end - q - 1);
                    if (!name.empty() && end < t.size() && (t[end] == '"' || t[end] == '\\') && env::find(name) == nullptr && !env_test_not_a_variable(name))
                        unlisted.push_back(name + " (" + f.path + ")");
                }
            }
        }
    }
    std::sort(bad.begin(), bad.end());
    bad.erase(std::unique(bad.begin(), bad.end()), bad.end());
    for (const std::string& b : bad) CB_CHECK_EQ(b, "reads the environment through core/env.hpp");
    for (const std::string& u : unlisted) CB_CHECK_EQ(u, "listed");
    CB_CHECK(bad.empty());
    CB_CHECK(unlisted.empty());
});

CB_TEST("core.env.every_row_of_the_table_is_read_by_some_code", [] {
    // A row whose name appears in no source file in quotes is a variable nothing reads (or a name that was changed in the code and not here).
    std::set<std::string> quoted;
    for (const EnvTestSource& f : env_test_sources()) {
        const std::string& t = f.text;
        for (std::size_t at = t.find('"'); at != std::string::npos; at = t.find('"', at + 1)) {
            std::size_t end = at + 1;
            while (end < t.size() && (is_word(t[end]) || t[end] == '(' || t[end] == ')')) ++end;
            if (end == at + 1 || end >= t.size()) continue;
            if (t[end] == '"' || t[end] == '\\') quoted.insert(t.substr(at + 1, end - at - 1));
        }
    }
    std::vector<std::string> unread;
    for (const env::Variable& v : env::variables()) {
        std::string name(v.name);
        if (name == "CB_*") name = "CB_";   // (read as env::family("CB_", key))
        else if (name.ends_with('*')) name.pop_back();
        if (quoted.contains(name)) continue;
        // the game runtime's pad and XUI settings are written without the CB_ (the code tries CB_<name>, then MC_<name>)
        if (v.reader == "runtime" && name.starts_with("CB_") && quoted.contains(name.substr(3))) continue;
        unread.push_back(std::string(v.name));
    }
    for (const std::string& u : unread) CB_CHECK_EQ(u, "read by some code");
    CB_CHECK(unread.empty());
});

CB_TEST("core.env.the_reference_page_matches_the_table", [] {
    // docs/reference/environment.md is `codebreaker help env --markdown`. After a change to the table, write the page again with
    // CB_REGOLD=1 cb_tests --filter core.env.the_reference_page, and review the diff.
    const stdfs::path page = (testing::data_path("") / ".." / "docs" / "reference" / "environment.md").lexically_normal();
    std::error_code ec;
    if (!stdfs::exists(page.parent_path().parent_path(), ec)) throw testing::Skipped("this checkout has no docs/ folder");
    stdfs::create_directories(page.parent_path(), ec);
    const std::string expected = env::reference_page();
    if (!stdfs::exists(page, ec)) fs::write_text(page, expected);
    CB_CHECK(testing::regold_golden(page, expected) == expected);
});
