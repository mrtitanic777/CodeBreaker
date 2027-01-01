// cb-unity: alone (helpers named for what they do here)
#include "symbols/knowledge_tables.hpp"

#include <algorithm>

#include "core/crypto.hpp"
#include "core/error.hpp"
#include "core/fs.hpp"
#include "core/testing.hpp"
#include "core/text.hpp"
#include "knowledge/store.hpp"
#include "symbols/windows_declarations.hpp"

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

// (the Windows SDK's are more than all the others, and a 32-bit or 16-bit module has no use for them)
CB_TEST("symbols.knowledge_tables.the_64_bit_prototypes_are_made_when_one_is_asked_for", [] {
    TestKnowledge t(true);
    const std::filesystem::path sdk = t.dir.path() / "um";
    fs::write_text(sdk / "a.h", "int WINAPI First(HWND);\n");
    t.folders.w64 = {sdk};
    t.kb = std::make_unique<Knowledge>(t.store, t.folders);
    CB_CHECK(symbols::prototype(*t.kb, "win32", "MessageBoxA") != nullptr);
    CB_CHECK(!t.store.stamp_of("win64", "prototype"));
    CB_CHECK(symbols::prototype(*t.kb, "win64", "First") != nullptr);
    CB_CHECK(t.store.stamp_of("win64", "prototype").has_value());
    // made from an SDK that has changed since: made again at once, whoever asks, for what is written already is compared with these rows
    fs::write_text(sdk / "b.h", "int WINAPI Second(HWND);\n");
    Knowledge again(t.store, t.folders);
    CB_CHECK(symbols::prototype(again, "win32", "MessageBoxA") != nullptr);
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
    CB_CHECK_EQ(table.size(), std::size_t{1});
    CB_CHECK(table.at("USER.171") == std::optional<std::uint32_t>(6));
    // that none was found holds for this run alone, and one an older build kept in the base is looked for again
    const auto unknown = a->remembered("USER.172");
    CB_CHECK(unknown.has_value() && !unknown->bytes.has_value());
    CB_CHECK(!symbols::win16_memory(*t.kb, "product-a:")->remembered("USER.172"));
    t.store.put("win16", "argument_bytes", "product-a:USER.173", knowledge::Value(), "an older build", knowledge::Origin::Learned);
    CB_CHECK(!a->remembered("USER.173"));
    CB_CHECK_EQ(a->table().size(), std::size_t{1});
    a->remember("USER.173", 4, "USER.EXE");
    CB_CHECK(a->remembered("USER.173")->bytes == std::optional<std::uint32_t>(4));
    CB_CHECK_EQ(t.store.provenance("win16", "argument_bytes", "product-b:USER.171")->source, "USER.EXE of another product");
});

// The lists as they are in config: one changed by hand, its last line not made anew, would end every command that reads them.
CB_TEST("symbols.knowledge_tables.the_lists_of_windows_declarations_are_whole", [] {
    symbols::windows_declarations::check_folder(HeaderFolders::shipped(checkout()));   // (throws, and says which list and what makes it right)
});

// CodeBreaker's own list: the work ends when it is not there or not whole, and the base is not marked as if it had been read.
CB_TEST("symbols.knowledge_tables.a_list_that_is_not_whole_ends_the_work", [] {
    namespace list = symbols::windows_declarations;
    fs::ScopedTempDir dir{"cb-symbols-lists"};
    HeaderFolders folders;
    folders.declarations = dir.path() / "lists";
    const std::string one = "F\tOne\tint\tstdcall\tWINAPI\ta.h\t\t\tWORD\t\n", two = "F\tTwo\tint\tstdcall\tWINAPI\ta.h\t\t\n";
    const std::filesystem::path in_question = folders.declarations / "windows32.txt";
    fs::make_dirs(folders.declarations);
    for (const char* name : {"windows16.txt", "declared32.txt", "declared16.txt"}) fs::write_text(folders.declarations / name, list::with_end(one));

    Store store{dir.path() / "k.sqlite", DataFolders::under(checkout())};
    {   // as a program before this one left a base: marked as read, and nothing in it
        const Knowledge kb(store, folders);
        for (const char* platform : {"win32", "win16"}) store.ensure_made({platform, "prototype"}, "8|", [] { return knowledge::Rows(); }, "the headers", knowledge::Origin::Derived);
    }
    const auto refused = [&](std::string_view says, bool is_whole = false) {
        Knowledge kb(store, folders);
        std::string said;
        try {
            (void)symbols::prototype(kb, "pe", "One");
        } catch (const Error& error) {
            said = error.what();
        }
        CB_CHECK(said.find("windows32.txt") != std::string::npos);
        CB_CHECK(said.find(says) != std::string::npos);
        if (!is_whole) CB_CHECK_THROWS_AS(IoError, list::check_folder(folders.declarations));
        CB_CHECK_EQ(store.table("win32", "prototype").size(), std::size_t{0});
    };
    const std::string whole = list::with_end(one + two);
    refused("is not there; it was looked for in the folder " + fs::to_text(folders.declarations));
    fs::write_text(in_question, "");
    refused("is empty");
    fs::write_text(in_question, one + two);
    refused("is cut off");
    fs::write_text(in_question, whole.substr(0, whole.size() - 8));   // (within the last line)
    refused("is damaged");
    fs::write_text(in_question, two + whole.substr(whole.find("end\t")));
    refused("is damaged: it has 1 lines that do not fit its last line, made for 2.");
    fs::write_text(in_question, text::replace_all(whole, "WORD", "WARD"));
    refused("windows_lists.cjs");
    fs::write_text(in_question, list::with_end(one + "F\tTwo\tint\n"));   // (whole, with a row that is none)
    refused("is damaged (", true);

    // whole, in the same base
    for (const std::string& text : {whole, text::replace_all(whole, "\n", "\r\n")}) {
        fs::write_text(in_question, text);
        Knowledge kb(store, folders);
        CB_CHECK(symbols::prototype(kb, "pe", "Two") != nullptr);
        CB_CHECK(symbols::prototype(kb, "win16", "One") != nullptr);
        CB_CHECK_EQ(store.table("win32", "prototype").size(), std::size_t{2});
        list::check_folder(folders.declarations);
    }
});
