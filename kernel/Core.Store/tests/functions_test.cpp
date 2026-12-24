// cb-unity: alone (test helpers named for this module)
// Tests of store/functions (where the function store is and how it is opened), on a store made in a temporary folder.
//
// Design notes: the verdict vocabulary (ORDER, TITLE, WEAK, IDENTIFIED, SCORED, classify) is verify/verdicts's and is
// not repeated here; `latest` answers classes, not their words;
// the state folder is an argument (nothing is read from settings), and opening a store for writing makes its folders (asking for the path alone makes nothing).
#include "store/functions.hpp"

#include "core/error.hpp"
#include "core/fs.hpp"
#include "core/testing.hpp"

namespace fn = cb::store::functions;
using cb::store::FunctionStore;
using cb::store::Record;
using cb::store::Class;
namespace stdfs = std::filesystem;

namespace {

struct NoEnv {
    cb::fs::ScopedEnv unset{"CB_FUNCTIONS_DB", std::nullopt};
};

Record record_of(std::string addr, std::string name, std::string source, std::string verdict) {
    Record r;
    r.addr = std::move(addr);
    r.name = std::move(name);
    r.source = std::move(source);
    r.sig = "sig-" + r.addr;
    r.verdict = std::move(verdict);
    return r;
}

}  // namespace

CB_TEST("store.functions.the_store_of_the_state_folder_keeps_its_databases_in_db", [] {
    NoEnv env;
    cb::fs::ScopedTempDir dir("cbstorefunctions");
    const stdfs::path state = dir.path() / "state";
    CB_CHECK(fn::default_path(state) == state / "functions.sqlite");
    CB_CHECK(fn::databases_folder(state) == state / "db");
    // a path of its own: beside it, db for functions.sqlite (in any case), <name>.db for any other name
    CB_CHECK(fn::databases_folder(state, dir.path() / "mine" / "functions.sqlite") == dir.path() / "mine" / "db");
    CB_CHECK(fn::databases_folder(state, dir.path() / "mine" / "FUNCTIONS.SQLITE") == dir.path() / "mine" / "db");
    CB_CHECK(fn::databases_folder(state, dir.path() / "x.sqlite") == dir.path() / "x.db");
    CB_CHECK(fn::databases_folder(state, dir.path() / "x.sqlite", true) == dir.path() / "x.db");
    CB_CHECK(fn::databases_folder(state, dir.path() / "a.b.sqlite", true) == dir.path() / "a.b.db");
    // told it is not one of its own, the path is ignored
    CB_CHECK(fn::databases_folder(state, dir.path() / "x.sqlite", false) == state / "db");
    // an empty path is no path
    CB_CHECK(fn::databases_folder(state, stdfs::path()) == state / "db");
});

CB_TEST("store.functions.the_environment_names_a_store_of_its_own", [] {
    cb::fs::ScopedTempDir dir("cbstorefunctions");
    const stdfs::path state = dir.path() / "state";
    const stdfs::path own = dir.path() / "elsewhere" / "scores.sqlite";
    cb::fs::ScopedEnv env("CB_FUNCTIONS_DB", cb::fs::to_text(own));
    CB_CHECK(fn::default_path(state) == own);
    CB_CHECK(fn::databases_folder(state) == dir.path() / "elsewhere" / "scores.db");
    cb::fs::ScopedEnv empty("CB_FUNCTIONS_DB", std::string_view(""));   // set but empty is not set
    CB_CHECK(fn::default_path(state) == state / "functions.sqlite");
    CB_CHECK(fn::databases_folder(state) == state / "db");
});

CB_TEST("store.functions.a_store_that_is_not_there_reads_as_empty", [] {
    NoEnv env;
    cb::fs::ScopedTempDir dir("cbstorefunctions");
    const stdfs::path state = dir.path() / "state";
    CB_CHECK(fn::open(state, std::nullopt, /*readonly=*/true) == nullptr);
    CB_CHECK(fn::overview(state).empty());
    CB_CHECK(fn::latest(state, "no-such-module").empty());
    CB_CHECK(!stdfs::exists(state));   // asking made nothing
});

CB_TEST("store.functions.the_overview_and_the_latest_classes_are_read_from_the_store", [] {
    NoEnv env;
    cb::fs::ScopedTempDir dir("cbstorefunctions");
    const stdfs::path state = dir.path() / "state";
    {
        const auto store = fn::open(state);   // for writing: the files and folders are made
        CB_CHECK(store != nullptr);
        store->add_module("sha-one", "alpha.dll", "C:/alpha.dll", "pe");
        store->add_profile("p", "{}");
        store->add_functions("sha-one", std::vector<std::string>{"10", "20", "30"});
        const std::vector<Record> rows = {record_of("10", "_a", "int a(){}", "equivalent"), record_of("20", "_b", "int b(){}", "divergent")};
        store->record_many("sha-one", "decompile", "r1", "p", rows);
    }
    CB_CHECK(stdfs::is_regular_file(state / "functions.sqlite"));
    CB_CHECK(stdfs::is_directory(state / "db"));
    const auto glance = fn::overview(state);
    CB_CHECK_EQ(glance.size(), 1U);
    CB_CHECK_EQ(glance[0].name, "alpha.dll");
    CB_CHECK_EQ(glance[0].kind, "pe");
    CB_CHECK_EQ(glance[0].functions, 3);
    CB_CHECK_EQ(glance[0].latest.at(Class::Verified), 1);
    CB_CHECK_EQ(glance[0].latest.at(Class::Unverified), 1);
    CB_CHECK_EQ(glance[0].latest.at(Class::NoSource), 1);   // 30 was never made anything of
    const auto classes = fn::latest(state, "sha-one");
    CB_CHECK_EQ(classes.size(), 2U);
    CB_CHECK(classes.at("10") == Class::Verified);
    CB_CHECK(classes.at("20") == Class::Unverified);
    CB_CHECK(fn::latest(state, "another").empty());
});

CB_TEST("store.functions.a_store_of_its_own_is_found_by_its_path", [] {
    NoEnv env;
    cb::fs::ScopedTempDir dir("cbstorefunctions");
    const stdfs::path state = dir.path() / "state";
    const stdfs::path own = dir.path() / "scratch" / "mine.sqlite";
    {
        const auto store = fn::open(state, own);
        store->add_module("m", "only.dll", "", "pe");
    }
    CB_CHECK(stdfs::is_regular_file(own));
    CB_CHECK(!stdfs::exists(state / "functions.sqlite"));   // the state's store is another
    CB_CHECK_EQ(fn::overview(state, own).size(), 1U);
    CB_CHECK(fn::overview(state).empty());
    CB_CHECK(fn::open(state, own, true) != nullptr);
    CB_CHECK(fn::open(state, dir.path() / "none.sqlite", true) == nullptr);
});
