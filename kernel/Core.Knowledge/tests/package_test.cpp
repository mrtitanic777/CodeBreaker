#include "knowledge/package.hpp"

#include <algorithm>

#include <nlohmann/json.hpp>

#include "core/crypto.hpp"
#include "core/fs.hpp"
#include "core/testing.hpp"
#include "knowledge/reads.hpp"
#include "knowledge/store.hpp"

// Behaviour pinned here:
//   * the queries are methods of a `Knowledge` that owns the base (a `Store`) and the header folders; there is no process-wide
//     state; what is made from the rows (the prototypes, the signatures, the argument sizes' memories) is symbols/knowledge_tables;
//   * platform() of a number other than 16 and 32 is its text.

using namespace cb;
using namespace cb::knowledge;

namespace {

std::filesystem::path checkout() { return std::filesystem::path(CB_SOURCE_DIR).parent_path(); }

// What the checkout's win16 model file holds (the tests count the file, not a number that goes stale when a call is modelled).
std::size_t win16_model_count() {
    const nlohmann::json j = nlohmann::json::parse(fs::read_text(checkout() / "config" / "knowledge" / "models" / "win16.json"));
    return j.at("functions").size();
}

struct TestKnowledge {
    fs::ScopedTempDir dir{"cb-knowledge-package"};
    Store store{dir.path() / "k.sqlite", DataFolders::under(checkout())};
    HeaderFolders folders;
    std::unique_ptr<Knowledge> kb;

    explicit TestKnowledge(bool with_headers = false) {
        if (with_headers) {
            fs::write_text(dir.path() / "nt" / "winuser.h",
                           "WINUSERAPI HWND WINAPI GetDlgItem(HWND hDlg, int nIDDlgItem);\n"
                           "int WINAPI MessageBoxA(HWND, LPCSTR, LPCSTR, UINT);\n");
            fs::write_text(dir.path() / "win" / "winuser.h", "int WINAPI LZRead(HFILE, void FAR *, int);\n");
            folders.w32 = {dir.path() / "nt"};
            folders.w16 = {dir.path() / "win"};
        }
        kb = std::make_unique<Knowledge>(store, folders);
    }
};

}  // namespace

CB_TEST("knowledge.package.platform_names", [] {
    CB_CHECK_EQ(platform("ne"), "win16");
    CB_CHECK_EQ(platform("pe"), "win32");
    CB_CHECK_EQ(platform("le"), "vxd");
    CB_CHECK_EQ(platform("mz"), "dos");
    CB_CHECK_EQ(platform("powerpc"), "xbox360");
    CB_CHECK_EQ(platform("16"), "win16");
    CB_CHECK_EQ(platform("32"), "win32");
    CB_CHECK_EQ(platform(16), "win16");
    CB_CHECK_EQ(platform(32), "win32");
    CB_CHECK_EQ(platform(64), "win64");
    CB_CHECK_EQ(platform(8), "8");
    CB_CHECK_EQ(platform("win16"), "win16");      // already the base's
    CB_CHECK_EQ(platform("nes"), "nes");          // none of the lanes': as it is
    CB_CHECK_EQ(known_platforms().size(), std::size_t{6});
    CB_CHECK_EQ(known_platforms()[0].name, "win16");
    CB_CHECK_EQ(known_platforms()[5].title, "Xbox 360");
});

CB_TEST("knowledge.package.bare_name", [] {
    CB_CHECK_EQ(bare_name("KERNEL.GLOBALALLOC"), "GLOBALALLOC");
    CB_CHECK_EQ(bare_name("USER32!FindWindowA"), "FindWindowA");
    CB_CHECK_EQ(bare_name("GetDlgItem"), "GetDlgItem");
    CB_CHECK_EQ(bare_name("USER.@171"), "USER.@171");       // not a function's name: as it is
    CB_CHECK_EQ(bare_name("a.b.c"), "a.b.c");
    CB_CHECK_EQ(bare_name(".x"), ".x");
    CB_CHECK_EQ(bare_name("x."), "x.");
    CB_CHECK_EQ(bare_name(""), "");
});

CB_TEST("knowledge.package.known_and_learn_record_the_reads", [] {
    TestKnowledge t;
    CB_CHECK(!t.kb->known("pe", "argument_bytes.code", "USER32.FindWindowA"));
    t.kb->learn("pe", "argument_bytes.code", "USER32.FindWindowA", Value(8), "user32.dll's code");
    Recording rec;
    const auto v = t.kb->known("win32", "argument_bytes.code", "USER32.FindWindowA");   // the lane's name and the base's agree
    CB_CHECK(v && *v->integer() == 8);
    CB_CHECK_EQ(t.store.provenance("win32", "argument_bytes.code", "USER32.FindWindowA")->origin, "learned");
    const auto reads = rec.reads()->sorted();
    CB_CHECK_EQ(reads.size(), std::size_t{1});
    CB_CHECK_EQ(reads[0].text(), "win32:argument_bytes.code:USER32.FindWindowA");
});

CB_TEST("knowledge.package.table_is_a_whole_kind_read", [] {
    TestKnowledge t;
    Recording rec;
    const Rows api = t.kb->table("ne", "api_model");   // authored: loaded from the checkout's file
    CB_CHECK_EQ(api.size(), win16_model_count());
    CB_CHECK(rec.reads()->contains(Read{"win16", "api_model", std::string(kWholeKind)}));
});

CB_TEST("knowledge.package.what_is_made_for_one_asker_is_not_kept", [] {
    TestKnowledge t;
    int made = 0;
    const auto make = [&]() -> std::shared_ptr<void> { return std::make_shared<int>(++made); };
    const auto number = [](const std::shared_ptr<void>& p) { return *static_cast<const int*>(p.get()); };
    std::weak_ptr<void> gone;
    {
        const std::shared_ptr<void> once = t.kb->cached("test:made", make, false);
        CB_CHECK_EQ(number(once), 1);
        gone = once;
    }
    CB_CHECK(gone.expired());
    CB_CHECK_EQ(number(t.kb->cached("test:made", make)), 2);          // made anew, and kept
    CB_CHECK_EQ(number(t.kb->cached("test:made", make, false)), 2);   // one that is kept is given
    CB_CHECK_EQ(made, 2);
});

CB_TEST("knowledge.package.api_model_hides_the_notes", [] {
    TestKnowledge t;
    const std::optional<Value> lock = t.kb->api_model("win16", "GLOBALLOCK");
    CB_CHECK(lock.has_value());
    CB_CHECK(lock->map() != nullptr);
    for (const auto& [key, value] : *lock->map()) CB_CHECK(!key.starts_with("_"));
    CB_CHECK(!lock->map()->empty());
    CB_CHECK(!t.kb->api_model("win16", "NoSuchFunction"));
    CB_CHECK(!t.kb->api_model("dos", "GLOBALLOCK"));


});

CB_TEST("knowledge.package.names_of_bodies", [] {
    TestKnowledge t;
    Recording rec;
    CB_CHECK(!t.kb->name("deadbeef"));
    t.kb->name_body("deadbeef", "LZStart");
    const auto n = t.kb->name("deadbeef");
    CB_CHECK(n && n->name == "LZStart" && n->source == "named by hand");
    CB_CHECK(rec.reads()->contains(Read{"bodies", "name", "deadbeef"}));
});

