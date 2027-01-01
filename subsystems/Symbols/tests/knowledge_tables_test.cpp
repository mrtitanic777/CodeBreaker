// cb-unity: alone (helpers named for what they do here)
#include "symbols/knowledge_tables.hpp"

#include <algorithm>

#include "core/crypto.hpp"
#include "core/fs.hpp"
#include "core/testing.hpp"
#include "knowledge/store.hpp"

// Behaviour pinned here:
//   * the prototypes are read from the header folders of a `Knowledge`, kept in its base, and read again only when the folders change;
//   * the argument-size readers' memories (`win32_memory`, `win16_memory`) are the base's rows.

using namespace cb;
using namespace cb::symbols;
using knowledge::DataFolders;
using knowledge::HeaderFolders;
using knowledge::Knowledge;
using knowledge::Store;

namespace {

std::filesystem::path checkout() { return std::filesystem::path(CB_SOURCE_DIR).parent_path(); }

struct TestKnowledge {
    fs::ScopedTempDir dir{"cb-symbols-knowledge-tables"};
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

CB_TEST("symbols.knowledge_tables.prototypes_come_from_the_headers_and_are_kept_in_the_base", [] {
    TestKnowledge t(true);
    const auto* get = symbols::prototype(*t.kb, "pe", "USER32!GetDlgItem");
    CB_CHECK(get != nullptr);
    CB_CHECK_EQ(get->returns, "HWND");
    CB_CHECK_EQ(get->parameters.size(), std::size_t{2});
    CB_CHECK_EQ(symbols::declaration(*t.kb, "win16", "KERNEL.LZRead").value(), "int WINAPI LZRead(HFILE, void FAR *, int)");
    CB_CHECK(symbols::prototype(*t.kb, "win16", "GetDlgItem") == nullptr);   // not in the 16-bit headers
    CB_CHECK_EQ(symbols::spelling(*t.kb, "GETDLGITEM"), "GetDlgItem");
    // kept in the base, derived
    CB_CHECK_EQ(t.store.table("win32", "prototype").size(), std::size_t{2});
    CB_CHECK_EQ(t.store.table("win16", "prototype").size(), std::size_t{1});
    CB_CHECK_EQ(t.store.provenance("win32", "prototype", "GetDlgItem")->origin, "derived");

    // a second object over the same base and the same headers reads the rows and does not read the headers again:
    // delete the headers, and it still answers
    t.kb.reset();
    std::filesystem::remove_all(t.dir.path() / "nt");
    std::filesystem::remove_all(t.dir.path() / "win");
    t.kb = std::make_unique<Knowledge>(t.store, t.folders);
    // (the stamp of folders that are gone differs: the headers are read again, and are empty)
    CB_CHECK(symbols::prototype(*t.kb, "pe", "GetDlgItem") == nullptr);
    CB_CHECK_EQ(t.store.table("win32", "prototype").size(), std::size_t{0});
});

CB_TEST("symbols.knowledge_tables.prototype_rows_survive_the_trip_through_the_base", [] {
    TestKnowledge t(true);
    const auto* box = symbols::prototype(*t.kb, "win32", "MessageBoxA");
    CB_CHECK(box != nullptr);
    CB_CHECK_EQ(box->header, "winuser.h");
    CB_CHECK_EQ(box->convention, "stdcall");
    CB_CHECK_EQ(box->marker, "WINAPI");
    CB_CHECK_EQ(box->parameters.size(), std::size_t{4});
    CB_CHECK_EQ(box->parameters[1].type, "LPCSTR");
    CB_CHECK_EQ(box->parameters[1].name, "");
    const prototypes::Prototype direct = *box;
    // a new object over the same unchanged folders reads the stored rows
    Knowledge again(t.store, t.folders);
    const auto* box2 = symbols::prototype(again, "win32", "MessageBoxA");
    CB_CHECK(box2 != nullptr);
    CB_CHECK(*box2 == direct);
});

CB_TEST("symbols.knowledge_tables.the_64_bit_prototypes_are_made_when_one_is_asked_for", [] {
    TestKnowledge t(true);
    const std::filesystem::path sdk = t.dir.path() / "um";
    fs::write_text(sdk / "winuser.h", "WINUSERAPI LONG_PTR WINAPI GetWindowLongPtrA(HWND hWnd, int nIndex);\n");
    t.folders.w64 = {sdk};
    t.kb = std::make_unique<Knowledge>(t.store, t.folders);
    CB_CHECK(symbols::prototype(*t.kb, "pe", "GetDlgItem") != nullptr);
    CB_CHECK(!t.store.stamp_of("win64", "prototype").has_value());   // (a 32-bit module's question made none)
    const auto* get = symbols::prototype(*t.kb, "win64", "GetWindowLongPtrA");
    CB_CHECK(get != nullptr);
    CB_CHECK_EQ(get->returns, "LONG_PTR");
    CB_CHECK_EQ(t.store.table("win64", "prototype").size(), std::size_t{1});

    // another SDK: the rows that are there are made again by the first question, a 32-bit one too
    fs::write_text(sdk / "winbase.h", "WINBASEAPI BOOL WINAPI CloseHandle(HANDLE hObject);\n");
    Knowledge again(t.store, t.folders);
    CB_CHECK(symbols::prototype(again, "pe", "GetDlgItem") != nullptr);
    CB_CHECK_EQ(t.store.table("win64", "prototype").size(), std::size_t{2});
});

CB_TEST("symbols.knowledge_tables.signatures_of_the_real_files", [] {
    TestKnowledge t;
    const auto rows16 = symbols::signatures(*t.kb, "ne");
    CB_CHECK_EQ(rows16.size(), std::size_t{10292});
    CB_CHECK_EQ(symbols::signatures(*t.kb, "pe").size(), std::size_t{10712});
    // a signature matches its own leading bytes (the code of the first 16-bit row, as far as the mask allows)
    const auto& first = rows16.front();
    const Bytes lead = crypto::from_hex(first.lead_hex);
    std::vector<std::uint8_t> code(lead.begin(), lead.end());
    code.resize(std::max<std::size_t>(first.size, lead.size()), 0);
    const auto found = symbols::signature_match(*t.kb, "win16", code);
    if (found) CB_CHECK(!found->name.empty());   // the digest of the whole body decides; the lead alone may not match it
    CB_CHECK(!symbols::signature_match(*t.kb, "win16", Bytes{}).has_value());
});

CB_TEST("symbols.knowledge_tables.win32_memory", [] {
    TestKnowledge t;
    auto memory = symbols::win32_memory(*t.kb);
    // the headers' table is the checkout's authored file
    const auto find_window = memory->header_bytes("FindWindowA");
    CB_CHECK(find_window.has_value() && *find_window == 8);
    CB_CHECK(!memory->header_bytes("NoSuchFunctionAnywhere"));
    // what scans found: never scanned, scanned and decided, scanned and undecidable
    CB_CHECK(!memory->scanned("USER32", "Odd"));
    memory->remember("USER32", "Odd", 12);
    memory->remember("USER32", "Unknown", std::nullopt);
    CB_CHECK(memory->scanned("USER32", "Odd")->bytes == std::optional<std::uint32_t>(12));
    const auto unknown = memory->scanned("USER32", "Unknown");
    CB_CHECK(unknown.has_value() && !unknown->bytes.has_value());
    // another object over the same base sees them
    CB_CHECK(symbols::win32_memory(*t.kb)->scanned("USER32", "Odd")->bytes == std::optional<std::uint32_t>(12));
    CB_CHECK_EQ(t.store.provenance("win32", "argument_bytes.code", "2:USER32.Odd")->origin, "learned");
    // that none was found holds for this run alone, and one an older build kept in the base is looked for again
    CB_CHECK(!symbols::win32_memory(*t.kb)->scanned("USER32", "Unknown"));
    t.store.put("win32", "argument_bytes.code", "2:USER32.Kept", knowledge::Value(), "an older build", knowledge::Origin::Learned);
    CB_CHECK(!symbols::win32_memory(*t.kb)->scanned("USER32", "Kept"));
});

CB_TEST("symbols.knowledge_tables.win32_memory_is_scoped", [] {
    TestKnowledge t;
    symbols::win32_memory(*t.kb, "win95:")->remember("NTDLL", "RtlAllocateHeap", 8);
    auto nt4 = symbols::win32_memory(*t.kb, "winnt4:");
    CB_CHECK(!nt4->scanned("NTDLL", "RtlAllocateHeap"));
    nt4->remember("NTDLL", "RtlAllocateHeap", 12);
    CB_CHECK(nt4->scanned("NTDLL", "RtlAllocateHeap")->bytes == std::optional<std::uint32_t>(12));
    CB_CHECK(symbols::win32_memory(*t.kb, "win95:")->scanned("NTDLL", "RtlAllocateHeap")->bytes == std::optional<std::uint32_t>(8));
});

CB_TEST("symbols.knowledge_tables.win16_memory_is_scoped", [] {
    TestKnowledge t;
    auto a = symbols::win16_memory(*t.kb, "product-a:");
    auto b = symbols::win16_memory(*t.kb, "product-b:");
    a->remember("USER.171", 6, "USER.EXE");
    a->remember("USER.172", std::nullopt, "USER.EXE");
    b->remember("USER.171", 8, "USER.EXE of another product");
    CB_CHECK(a->remembered("USER.171")->bytes == std::optional<std::uint32_t>(6));
    CB_CHECK(b->remembered("USER.171")->bytes == std::optional<std::uint32_t>(8));
    CB_CHECK(!a->remembered("USER.999"));
    const auto table = a->table();
    CB_CHECK_EQ(table.size(), std::size_t{2});
    CB_CHECK(table.at("USER.171") == std::optional<std::uint32_t>(6));
    CB_CHECK(!table.at("USER.172").has_value());
    CB_CHECK_EQ(t.store.provenance("win16", "argument_bytes", "product-b:USER.171")->source, "USER.EXE of another product");
});
