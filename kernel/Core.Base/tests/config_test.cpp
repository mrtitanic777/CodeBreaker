// Tests of base/config: settings.json, the defaults, the CB_<KEY> overrides, and what is built from them.
#include "base/config.hpp"

#include "base/tree_config.hpp"

#include "core/error.hpp"
#include "core/fs.hpp"
#include "core/testing.hpp"

namespace stdfs = std::filesystem;
using cb::config::Config;

namespace {

// A checkout folder with the given settings.json text (none when empty).
struct Checkout {
    cb::fs::ScopedTempDir dir{"cbconfig"};
    explicit Checkout(std::string_view settings = {}) {
        if (!settings.empty()) cb::fs::write_text(dir.path() / "settings.json", settings);
    }
    Config load() const { return Config::load(dir.path()); }
};

}  // namespace

CB_TEST("base.config.defaults_without_a_settings_file", [] {
    const cb::fs::ScopedEnv s("CB_STATE", std::nullopt), t("CB_TARGET", std::nullopt), c("CB_CORPUS", std::nullopt);
    const Checkout co;
    const Config cfg = co.load();
    CB_CHECK_EQ(cfg.text("target"), "");   // (no built-in target: the work folder names it)
    CB_CHECK_EQ(cfg.text("struct_recovery"), "all");
    CB_CHECK_EQ(cfg.text("not_a_setting"), "");
    CB_CHECK(!cfg.path("openwatcom").has_value());   // no default: not set
    CB_CHECK(cfg.state() == (co.dir.path() / "work" / "state").lexically_normal());   // (no work folder, no "state" setting)
    CB_CHECK(!cfg.path("corpus").has_value());        // no target is named by CodeBreaker: the work folder names its corpus
    CB_CHECK(!cfg.work_folder().has_value());
});

CB_TEST("base.config.settings_file_values_and_kinds", [] {
    const cb::fs::ScopedEnv w("CB_WORKERS", std::nullopt), l("CB_LOW_LOAD", std::nullopt), m("CB_MIN_FREE_GB", std::nullopt),
        st("CB_STATE", std::nullopt), o("CB_OPENWATCOM", std::nullopt);
    const std::string watcom = cb::testing::rooted("WATCOM");
    const Checkout co(R"({"workers": 6, "low_load": "yes", "min_free_gb": 2.5, "state": "mystate",
                          "openwatcom": ")" + watcom + R"(", "threads": "", "a_list": [1, 2], "struct_recovery": "32"})");
    const Config cfg = co.load();
    CB_CHECK_EQ(cfg.integer("workers").value_or(-1), 6);
    CB_CHECK(cfg.truthy("low_load"));
    CB_CHECK(cfg.number("min_free_gb").value_or(0) == 2.5);
    CB_CHECK(cfg.state() == (co.dir.path() / "mystate").lexically_normal());   // a relative path: against the checkout
    CB_CHECK(cfg.path("openwatcom") == stdfs::path(watcom).lexically_normal());
    CB_CHECK_EQ(cfg.text("threads"), "");     // an empty string is "not set"
    CB_CHECK(!cfg.truthy("threads"));
    CB_CHECK_EQ(cfg.text("a_list"), "");      // not a scalar: not a setting
    CB_CHECK_EQ(cfg.text("struct_recovery"), "32");
    CB_CHECK_EQ(cfg.text("workers"), "6");
    CB_CHECK_EQ(cfg.text("low_load"), "yes");

    const cb::parallel::WorkerPolicy p = cfg.worker_policy();
    CB_CHECK_EQ(p.workers, 6);
    CB_CHECK(p.low_load);
    const cb::base::budget::Limits b = cfg.budget_limits();
    CB_CHECK(b.min_free_gb == 2.5);
    CB_CHECK(b.slot_dir == cfg.state() / "slots");
});

// settings.json is shared by both systems: off Windows a path with a drive names nothing, so the tool is looked for as if it were not set.
CB_TEST("base.config.a_windows_path_is_a_setting_on_windows_only", [] {
    const cb::fs::ScopedEnv o("CB_OPENWATCOM", std::nullopt), t("CB_TARGET", std::nullopt);
    const Checkout co(R"({"openwatcom": "C:/WATCOM", "target": "C:/x"})");
    const Config cfg = co.load();
    const bool windows = !cb::fs::is_foreign_path("C:/WATCOM");
    CB_CHECK(cfg.path("openwatcom").has_value() == windows);
    CB_CHECK(cfg.source("openwatcom") == (windows ? Config::Source::SettingsFile : Config::Source::None));
    CB_CHECK_EQ(cfg.text("target"), "C:/x");   // (no path setting: text as it is)
});

CB_TEST("base.config.the_environment_wins", [] {
    const Checkout co(R"({"target": "win98", "workers": 3})");
    const cb::fs::ScopedEnv t("CB_TARGET", "win1.0"), w("CB_WORKERS", "9"), e("CB_TARGET_EMPTY", std::nullopt);
    const Config cfg = co.load();
    CB_CHECK_EQ(cfg.text("target"), "win1.0");
    CB_CHECK_EQ(cfg.integer("workers").value_or(0), 9);
    {
        const cb::fs::ScopedEnv empty("CB_TARGET", "");   // an empty variable does not override
        CB_CHECK_EQ(cfg.text("target"), "win98");
    }
});

CB_TEST("base.config.truthy_words", [] {
    for (const char* no : {"", "0", "false", "No", "OFF", "none", " false "}) {
        const cb::fs::ScopedEnv e("CB_LOW_LOAD", std::string(no));
        const Checkout co(std::string(R"({"low_load": ")") + no + "\"}");
        CB_CHECK(!co.load().truthy("low_load"));
    }
    const cb::fs::ScopedEnv e("CB_LOW_LOAD", std::nullopt);
    CB_CHECK(Checkout(R"({"low_load": true})").load().truthy("low_load"));
    CB_CHECK(Checkout(R"({"low_load": 1})").load().truthy("low_load"));
    CB_CHECK(!Checkout(R"({"low_load": 0})").load().truthy("low_load"));
});

CB_TEST("base.config.only_path_settings_are_joined", [] {
    const cb::fs::ScopedEnv t("CB_TARGET", std::nullopt);
    const Checkout co(R"({"target": "win95"})");
    // "target" is not a path setting: a relative-looking value stays as it is
    CB_CHECK(co.load().path("target") == stdfs::path("win95"));
});

CB_TEST("base.config.corpora_and_products", [] {
    const cb::fs::ScopedEnv t("CB_TARGET", std::nullopt), c("CB_CORPUS", std::nullopt), r("CB_REFERENCE", std::nullopt),
        st("CB_STATE", std::nullopt);
    const std::string old = cb::testing::rooted("old");
    const Checkout co(R"({"target": "win95", "corpus": "files95", "corpora": {"win98": "files98", "win1.0": ")" + old + R"(", "bad": 3},
                          "reference": "ref"})");
    const Config cfg = co.load();
    const auto corpora = cfg.corpora();
    CB_CHECK_EQ(corpora.size(), 3u);   // the target's "corpus" joins the listed two; a folder that is not text does not
    CB_CHECK(corpora.at("win95") == (co.dir.path() / "files95").lexically_normal());
    CB_CHECK(corpora.at("win98") == (co.dir.path() / "files98").lexically_normal());
    CB_CHECK(corpora.at("win1.0") == stdfs::path(old).lexically_normal());

    const cb::base::Products p = cfg.products();
    CB_CHECK_EQ(p.target, "win95");
    CB_CHECK(p.target_folder == (co.dir.path() / "files95").lexically_normal());
    CB_CHECK_EQ(p.listed.size(), 2u);
    CB_CHECK(p.checkout_root == co.dir.path());
    CB_CHECK(p.reference == (co.dir.path() / "ref").lexically_normal());
});

CB_TEST("base.config.a_listed_target_is_not_replaced_by_corpus", [] {
    const cb::fs::ScopedEnv t("CB_TARGET", std::nullopt), c("CB_CORPUS", std::nullopt);
    const Checkout co(R"({"corpus": "files95", "corpora": {"win95": "elsewhere"}})");
    CB_CHECK(co.load().corpora().at("win95") == (co.dir.path() / "elsewhere").lexically_normal());
});

CB_TEST("base.config.a_damaged_settings_file_is_a_format_error", [] {
    CB_CHECK_THROWS_AS(cb::FormatError, (void)Checkout("{ not json").load());
    CB_CHECK_THROWS_AS(cb::FormatError, (void)Checkout("[1, 2]").load());
});

CB_TEST("base.config.state_inside_makes_the_folder", [] {
    const cb::fs::ScopedEnv st("CB_STATE", std::nullopt);
    const Checkout co;
    const stdfs::path p = co.load().state("cache/kind/file.bin");
    CB_CHECK(stdfs::is_directory(p.parent_path()));
    CB_CHECK(!stdfs::exists(p));
});

CB_TEST("base.config.main_checkout_of_a_worktree", [] {
    const Checkout main_co, wt;
    CB_CHECK(main_co.load().main_checkout() == main_co.dir.path());   // no .git file: itself
    const stdfs::path gitdir = main_co.dir.path() / ".git" / "worktrees" / "agent-x";
    cb::fs::make_dirs(gitdir);
    cb::fs::write_text(wt.dir.path() / ".git", "gitdir: " + cb::fs::to_text(gitdir) + "\n");
    CB_CHECK(wt.load().main_checkout() == main_co.dir.path().lexically_normal());
    cb::fs::write_text(wt.dir.path() / ".git", "gitdir: C:/somewhere/else\n");   // not a worktree of a main checkout
    CB_CHECK(wt.load().main_checkout() == wt.dir.path());
});

// What a test in a worktree works with: the worktree's own config folder, and the settings and tools of the main checkout.
CB_TEST("base.config.a_test_of_a_worktree_reads_its_own_tree", [] {
    const cb::fs::ScopedEnv o("CB_OPENWATCOM", std::nullopt), p("CB_PPC_BINUTILS", std::nullopt), w("CB_WORKERS", std::nullopt), f("CB_WORK_FOLDER", std::nullopt),
        c("CB_CORPUS", std::nullopt), t("CB_TARGET", std::nullopt), s("CB_STATE", std::nullopt);
    const Checkout main_co(R"({"openwatcom": "toolchains/watcom", "workers": 3, "work_folder": "project"})"), wt;
    const stdfs::path main_root = main_co.dir.path().lexically_normal(), gitdir = main_root / ".git" / "worktrees" / "agent-x";
    cb::fs::make_dirs(gitdir);
    cb::fs::make_dirs(main_root / "toolchains");
    cb::fs::write_text(wt.dir.path() / ".git", "gitdir: " + cb::fs::to_text(gitdir) + "\n");
    const stdfs::path list = stdfs::path("knowledge") / "windows" / "declarations" / "windows32.txt";
    cb::fs::write_text(main_root / "config" / list, "the main checkout's");
    cb::fs::write_text(wt.dir.path() / "config" / list, "the worktree's");

    const Config cfg = cb::testing::config_of_tree(wt.dir.path());
    CB_CHECK(cfg.checkout_root() == wt.dir.path());
    CB_CHECK_EQ(cb::fs::read_text(cfg.config_root() / list), "the worktree's");
    CB_CHECK_EQ(cfg.integer("workers").value_or(0), 3);
    CB_CHECK(cfg.path("openwatcom") == main_root / "toolchains" / "watcom");                 // (written against the main checkout)
    CB_CHECK(cfg.path("ppc_binutils") == main_root / "toolchains" / "powerpc-binutils");     // (and a default is found there)
    CB_CHECK(cfg.work_folder() == main_root / "project");
    CB_CHECK(cb::testing::tools_folder(wt.dir.path()) == main_root);
    CB_CHECK(!Config::load(wt.dir.path()).path("openwatcom").has_value());                   // what a program reads there is as before

    // a worktree with settings and tools of its own uses those
    cb::fs::write_text(wt.dir.path() / "settings.json", R"({"workers": 5})");
    cb::fs::make_dirs(wt.dir.path() / "toolchains");
    CB_CHECK_EQ(cb::testing::config_of_tree(wt.dir.path()).integer("workers").value_or(0), 5);
    CB_CHECK(cb::testing::tools_folder(wt.dir.path()) == wt.dir.path());
});

CB_TEST("base.config.another_process_has_the_tools_this_one_found", [] {
    const cb::fs::ScopedEnv j("CB_JAVA", std::nullopt), v("CB_VISUAL_STUDIO", std::nullopt);
    const std::string mine = cb::fs::is_foreign_path("C:/mine") ? "/mine/java" : "C:/mine/java.exe";   // (a path of this system)
    const Checkout co("{\"java\": \"" + mine + "\"}");
    Config cfg = co.load();
    cfg.take_found({{"java", "C:/found/java.exe"}, {"visual_studio", "C:/found/vs"}});
    CB_CHECK_EQ(cfg.text("visual_studio"), "C:/found/vs");
    CB_CHECK(cfg.source("visual_studio") == Config::Source::Host);
    CB_CHECK_EQ(cfg.text("java"), mine);   // settings.json wins, as over what is found by looking
    // what it hands on is what it was given, less what the settings say themselves
    CB_CHECK(cfg.found_on_host() == (std::map<std::string, std::string>{{"visual_studio", "C:/found/vs"}}));
});

CB_TEST("base.config.find_checkout_honours_the_environment", [] {
    const Checkout co;
    const cb::fs::ScopedEnv e("CB_CHECKOUT_ROOT", cb::fs::to_text(co.dir.path()));
    CB_CHECK(cb::config::find_checkout() == co.dir.path());
});

CB_TEST("base.config.the_work_folder_names_its_own_layout", [] {
    const cb::fs::ScopedEnv w("CB_WORK_FOLDER", std::nullopt), c("CB_CORPUS", std::nullopt), t("CB_TARGET", std::nullopt),
        i("CB_WIN95_SETUP_ISO", std::nullopt), b("CB_WIN95_BOOT", std::nullopt);
    const Checkout co(R"({"work_folder": "../project", "win95_boot": "boot-here"})");
    const stdfs::path work = (co.dir.path() / "../project").lexically_normal();
    cb::fs::make_dirs(work);
    cb::fs::write_text(work / "codebreaker.json", R"({"target": "win42", "corpus": "design/corpus/files",
        "win95_setup_iso": "design/media/setup.iso", "win95_boot": "design/boot", "corpora": {"old": "olds"}})");
    const Config cfg = co.load();
    CB_CHECK(cfg.work_folder() == work);
    CB_CHECK(cfg.work_file() == work / "codebreaker.json");
    CB_CHECK_EQ(cfg.text("target"), "win42");                                       // the work folder's, over the default
    CB_CHECK(cfg.path("corpus") == work / "design" / "corpus" / "files");           // relative to the work folder
    CB_CHECK(cfg.path("win95_setup_iso") == work / "design" / "media" / "setup.iso");
    CB_CHECK(cfg.path("win95_boot") == (co.dir.path() / "boot-here").lexically_normal());   // settings.json wins over it
    CB_CHECK(cfg.corpora().at("old") == work / "olds");
    CB_CHECK(cfg.corpora().at("win42") == work / "design" / "corpus" / "files");
    CB_CHECK(cfg.has_corpora());
    std::error_code ec;
    stdfs::remove_all(work, ec);
});
