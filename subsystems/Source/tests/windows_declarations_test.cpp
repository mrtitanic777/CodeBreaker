// Tests of the list of Windows' declarations: its reader and writer, and what the shipped list (config/knowledge/windows/declarations) says.
#include <algorithm>
#include <map>

#include "core/crypto.hpp"
#include "core/error.hpp"
#include "core/fs.hpp"
#include "core/testing.hpp"
#include "source/readable.hpp"
#include "symbols/prototypes.hpp"
#include "symbols/windows_declarations.hpp"

using namespace cb;

namespace {

namespace proto = symbols::prototypes;
namespace list = symbols::windows_declarations;

std::filesystem::path shipped() { return proto::HeaderFolders::shipped(testing::data_path("..").lexically_normal()); }

std::string types(const proto::Prototype* p) {
    if (p == nullptr) return "not there";
    std::string out = p->returns + " " + p->convention + "(";
    for (const proto::Parameter& a : p->parameters) out += (&a == &p->parameters.front() ? "" : ", ") + a.type;
    return out + ")";
}

}  // namespace

CB_TEST("source.windows_declarations.a_list_is_read_as_it_was_written", [] {
    const std::string text =
        "F\tGetDlgItem\tHWND\tstdcall\tWINAPI\twinuser.h\t\t\tHWND\thDlg\tint\t\n"
        "F\tNothing\tvoid\tcdecl\tWINAPIV\ta.h\t\t\n"
        "S\tPOINT\t8\t4\t0\t4\t-\tx\tint4\t4\t4\tp\ty\tuint4\n"
        "S\tUnknown\t-\n"
        "D\tRECT\tint\tleft\t1\tBYTE\trest\t6\n"
        "P\tLPPOINT\tPOINT\n"
        "C\tWM_PAINT\t15\twinuser.h\n"
        "C\tWM_TOUCH\t576\twinuser.h\tlater\n";
    const list::Declarations read = list::parse(text);
    CB_CHECK_EQ(list::write(read), text);
    CB_CHECK_EQ(types(read.functions.find("GetDlgItem")), "HWND stdcall(HWND, int)");
    CB_CHECK_EQ(read.functions.find("GetDlgItem")->parameters[0].name, "hDlg");
    CB_CHECK_EQ(types(read.functions.find("Nothing")), "void cdecl()");
    CB_CHECK_EQ((*read.structures.structs.find("POINT"))->size, 8u);
    CB_CHECK((*read.structures.structs.find("POINT"))->fields[1].pointer);
    CB_CHECK(!read.structures.structs.find("Unknown")->has_value());
    CB_CHECK_EQ(read.declared.at(0).fields.at(1).count, 6);
    CB_CHECK_EQ(*read.structures.pointers.find("LPPOINT"), "POINT");
    CB_CHECK_EQ(read.constants.at(0).value, 15u);
    CB_CHECK(!read.constants.at(0).later && read.constants.at(1).later);
    // only what is wanted, and a line of no kind is refused all the same
    CB_CHECK_EQ(list::write(list::parse(text, {.functions = false, .constants = false, .others = false})),
                "S\tPOINT\t8\t4\t0\t4\t-\tx\tint4\t4\t4\tp\ty\tuint4\nS\tUnknown\t-\nP\tLPPOINT\tPOINT\n");
    CB_CHECK_EQ(list::write(list::parse(text, {.functions = false, .structures = false, .others = false})),
                "C\tWM_PAINT\t15\twinuser.h\nC\tWM_TOUCH\t576\twinuser.h\tlater\n");
    CB_CHECK_THROWS_AS(FormatError, list::parse("X\tname\n", {.functions = false, .structures = false, .constants = false, .others = false}));
    for (const char* wrong : {"X\tname\n", "C\tNAME\tnumber\ta.h\n", "C\tNAME\t1\n", "C\tNAME\t1\ta.h\tnewer\n", "F\tName\tint\n", "S\tName\t8\t4\t0\n", "P\tA\tB\nS\tA\t-\nS\tA\t-\n"})
        CB_CHECK_THROWS_AS(FormatError, list::parse(wrong));
});

// (the numbers change with the list: they say that it is the one that was compared with Microsoft's headers)
CB_TEST("source.windows_declarations.the_shipped_list_is_whole", [] {
    struct Expected {
        std::filesystem::path file;
        std::size_t functions, structures, pointers, declared, constants;
        std::string checksum;
    };
    const std::vector<Expected> lists = {
        {list::list32(shipped()), 11343, 13563, 7056, 0, 47119,
         "9afa22eb33e58e6d877b61b70ad81b181cec77fb17010544577746c7fcb54188"},
        {list::list16(shipped()), 2226, 0, 0, 72, 7483,
         "57006e44d5cdc7978ffa4bc9fd1e7ced8edfb2b778700358a3897a7355fdff52"}};
    for (const Expected& e : lists) {
        const std::string entries = list::text_of(e.file);   // (without the last line)
        CB_CHECK_EQ(crypto::to_hex(crypto::sha256(as_bytes(entries))), e.checksum);
        const list::Declarations read = list::read(e.file);
        CB_CHECK_EQ(read.functions.size(), e.functions);
        CB_CHECK_EQ(read.structures.structs.size(), e.structures);
        CB_CHECK_EQ(read.structures.pointers.size(), e.pointers);
        CB_CHECK_EQ(read.declared.size(), e.declared);
        CB_CHECK_EQ(read.constants.size(), e.constants);
    }
});

// Some entries of each kind, written out by hand.
CB_TEST("source.windows_declarations.known_entries", [] {
    const list::Declarations w32 = list::read(list::list32(shipped())), w16 = list::read(list::list16(shipped()));
    CB_CHECK_EQ(types(w32.functions.find("GetDlgItem")), "HWND stdcall(HWND, int)");
    CB_CHECK_EQ(types(w32.functions.find("wsprintfA")), "int cdecl(LPSTR, LPCSTR, ...)");
    CB_CHECK_EQ(types(w32.functions.find("InitCommonControls")), "void stdcall()");
    CB_CHECK_EQ(types(w16.functions.find("GlobalAlloc")), "HGLOBAL stdcall(UINT, DWORD)");
    CB_CHECK_EQ(types(w16.functions.find("LockResource")), "void FAR * stdcall(HGLOBAL)");

    const auto size = [&](const char* name) {
        const auto* s = w32.structures.structs.find(name);
        return s != nullptr && s->has_value() ? (*s)->size : 0u;
    };
    CB_CHECK_EQ(size("RECT"), 16u);
    CB_CHECK_EQ(size("WNDCLASSA"), 40u);
    CB_CHECK_EQ(size("PRINTDLGA"), 66u);       // (packed to one byte)
    CB_CHECK_EQ(size("WAVEFORMATEX"), 18u);
    CB_CHECK_EQ(size("WIN32_FIND_DATAA"), 320u);        // (a FILETIME lies at a multiple of four)
    CB_CHECK_EQ(size("BY_HANDLE_FILE_INFORMATION"), 52u);
    CB_CHECK_EQ(*w32.structures.pointers.find("LPRECT"), "RECT");
    const auto rect = std::find_if(w16.declared.begin(), w16.declared.end(), [](const auto& s) { return s.name == "RECT"; });
    CB_CHECK(rect != w16.declared.end());
    if (rect != w16.declared.end()) CB_CHECK(rect->fields == (std::vector<list::DeclaredField>{{"int", "left"}, {"int", "top"}, {"int", "right"}, {"int", "bottom"}}));

    for (const list::Declarations* both : {&w32, &w16}) {
        std::map<std::string, std::uint32_t> values;
        for (const list::Constant& c : both->constants) values.emplace(c.name, c.value);
        CB_CHECK_EQ(values["WM_PAINT"], 15u);
        CB_CHECK_EQ(values["MB_OKCANCEL"], 1u);
        CB_CHECK_EQ(values["WS_OVERLAPPEDWINDOW"], 0xCF0000u);
    }
});

// The names a program's 16-bit calls are written with, on any computer.
CB_TEST("source.windows_declarations.are_enough_for_the_names_of_windows", [] {
    const proto::HeaderFolders folders = proto::HeaderFolders::standard({}, testing::data_path("..").lexically_normal());
    CB_CHECK(folders.w16.empty() && folders.w32.empty());
    const proto::PrototypeTable table(proto::read_headers(folders));
    CB_CHECK_EQ(table.spelling("GLOBALALLOC"), "GlobalAlloc");
    CB_CHECK_EQ(table.spelling("_LOPEN"), "_lopen");
    CB_CHECK_EQ(table.spelling("OUTPUTDEBUGSTRING"), "OutputDebugString");
    const proto::Prototype* lock = table.of("LOCKRESOURCE", proto::Bits::W16);
    CB_CHECK(lock != nullptr);
    if (lock != nullptr) CB_CHECK(!lock->returns.empty() && lock->returns != "void");
    const source::readable::Sdk sdk = source::readable::Sdk::read(folders, table);
    CB_CHECK_EQ(sdk.value("WM_PAINT").value_or(0), 15u);
    CB_CHECK(sdk.structures().layout("RECT") != nullptr);
    // a number has the name of 1995 or none: 0x240 is no touch, 0x40000 no message of a service, 0x1000000 nothing to undo
    CB_CHECK(!sdk.constant("SendMessageA", "Msg", 0x240));
    CB_CHECK_EQ(sdk.constant("SendMessageA", "Msg", 0x4E).value_or(""), "WM_NOTIFY");
    CB_CHECK_EQ(sdk.constant("SendMessageA", "Msg", 0x219).value_or(""), "WM_DEVICECHANGE");
    CB_CHECK_EQ(sdk.constant("MessageBoxA", "uType", 0x40000).value_or(""), "MB_TOPMOST");
    CB_CHECK_EQ(sdk.value("TBN_BEGINDRAG").value_or(0), 0xFFFFFD43u);
    CB_CHECK_EQ(sdk.constant("RegSetValueExA", "dwType", 1).value_or(""), "REG_SZ");
    CB_CHECK(!sdk.constant("VirtualAlloc", "flProtect", 0x40000));
});
