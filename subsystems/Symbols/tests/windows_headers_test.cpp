// Tests of the headers of Windows that are made from CodeBreaker's lists (symbols/windows_headers).
#include <algorithm>
#include <regex>
#include <set>
#include <sstream>
#include <string>

#include "core/error.hpp"
#include "core/fs.hpp"
#include "core/testing.hpp"
#include "core/text.hpp"
#include "symbols/prototypes.hpp"
#include "symbols/windows_headers.hpp"

using namespace cb;
using symbols::windows_headers::WindowsHeaders;

namespace {

bool has(const std::string& text, std::string_view line) { return text.find(std::string(line) + "\n") != std::string::npos; }

const WindowsHeaders& shipped() {
    static const WindowsHeaders made = WindowsHeaders::read(symbols::prototypes::HeaderFolders::shipped(testing::data_path("..").lexically_normal()));
    return made;
}

}  // namespace

CB_TEST("symbols.windows_headers.every_kind_of_entry_is_written", [] {
    const WindowsHeaders made = WindowsHeaders::parse(
        "F\tCloseWindow\tBOOL\tstdcall\tWINAPI\ta.h\tuser32.dll\t\tHWND\thWnd\n"
        "F\tInNoDll\tBOOL\tstdcall\tWINAPI\ta.h\t\t\tHWND\thWnd\n"
        "C\tWM_PAINT\t15\ta.h\n"
        "C\tWM_TOUCH\t576\ta.h\tlater\n",
        "I\tb.h\ta.h\n"
        "T\tBOOL\ta.h\tint\n"
        "H\tHWND\ta.h\n"
        "R\ttagPAIR\ta.h\tstruct\t8\tBOOL\t\tleft\t\tBOOL\t\tright\t[2]\n"
        "M\tBOTH\tb.h\t(a, b)\t((a) + (b))\n");
    CB_CHECK(made.names() == (std::vector<std::string>{"a.h", "b.h"}));
    const std::string a = made.text("A.H").value(), b = made.text("b.h").value();
    CB_CHECK(has(a, "typedef int BOOL;"));
    CB_CHECK(has(a, "#define WM_PAINT 0xF"));
    CB_CHECK(a.find("CloseWindow") != std::string::npos);
    CB_CHECK(a.find("InNoDll") == std::string::npos);
    CB_CHECK(a.find("right[2];") != std::string::npos);
    CB_CHECK(has(b, "#include <a.h>"));
    CB_CHECK(has(b, "#define BOTH(a, b) ((a) + (b))"));
    CB_CHECK(!made.text("c.h"));
    CB_CHECK_THROWS_AS(FormatError, WindowsHeaders::parse("", "Q\tnothing\n"));
});

// An interface is a class for C++, and for C a table with the functions of those it comes from first.
CB_TEST("symbols.windows_headers.an_interface_for_both_languages", [] {
    const std::string rows = "Y\tIFirst\ta.h\t\t00000000-0000-0000-c000-000000000046\tULONG\tAddRef\t\n";
    const std::string text = WindowsHeaders::parse("", rows + "Y\tINext\ta.h\tIFirst\t0000010c-0000-0000-c000-000000000046\tHRESULT\tWalk\tBOOL (__stdcall *)(int, int), void **\n").text("a.h").value();
    for (const char* line : {"extern const IID IID_INext;", "struct INext : public IFirst {", "    virtual HRESULT __stdcall Walk(BOOL (__stdcall *)(int, int), void **) = 0;", "    ULONG (__stdcall *AddRef)(INext *);",
                             "    HRESULT (__stdcall *Walk)(INext *, BOOL (__stdcall *)(int, int), void **);", "#define INext_AddRef(object) (object)->lpVtbl->AddRef(object)",
                             "#define INext_Walk(object, a1, a2) (object)->lpVtbl->Walk(object, a1, a2)"})
        CB_CHECK(has(text, line));
    CB_CHECK_THROWS_AS(FormatError, WindowsHeaders::parse("", "Y\tINext\ta.h\tINone\t0\n").text("a.h"));
});

CB_TEST("symbols.windows_headers.sixteen_bits", [] {
    const WindowsHeaders made = WindowsHeaders::parse(
        "F\tCloseWindow\tvoid\tstdcall\tWINAPI\twindows.h\tUSER.43\t\tHWND\thWnd\n"
        "F\twsprintf\tint\tcdecl\tCDECL\twindows.h\tUSER.420\t\t...\t\n",
        "T\tUINT\twindows.h\tunsigned int\n"
        "H\tHWND\twindows.h\n"
        "H\tHHOOK\twindows.h\tfar\n"
        "N\tDS_SETFONT\twindows.h\t\t64L\n"
        "R\ttagPAIR\twindows.h\tstruct\t1\tHWND\t\tleft\t\n"
        "R\ttagPLAIN\twindows.h\tstruct\t\tUINT\t\tleft\t\n",
        true);
    const std::string text = made.text("windows.h").value();
    for (const char* line : {"#ifndef _INC_WINDOWS", "typedef const struct HWND__ { int none; } __near *HWND;", "typedef UINT HWND;", "typedef const struct HHOOK__ { int none; } __far *HHOOK;",
                             "typedef DWORD HHOOK;", "#define DS_SETFONT 0x40L", "#pragma pack(1)", "#pragma pack()", "void __far __pascal CloseWindow(HWND);", "int __far __cdecl wsprintf(...);"})
        CB_CHECK(has(text, line));
    CB_CHECK(text.find("pack(push") == std::string::npos);
    CB_CHECK(text.find("dllimport") == std::string::npos);

    const WindowsHeaders shipped16 = WindowsHeaders::read16(symbols::prototypes::HeaderFolders::shipped(testing::data_path("..").lexically_normal()));
    const std::string windows = shipped16.text("windows.h").value();
    for (const char* line : {"#define WM_PAINT 0xF", "typedef unsigned long DWORD;", "int __far __pascal MessageBox(HWND, LPCSTR, LPCSTR, UINT);"}) CB_CHECK(has(windows, line));
    for (const std::string& name : shipped16.names()) CB_CHECK(shipped16.text(name).has_value());
});

CB_TEST("symbols.windows_headers.the_shipped_lists", [] {
    const std::vector<std::string> names = shipped().names();
    for (const char* name : {"windows.h", "commctrl.h", "commdlg.h", "dciman.h", "mmsystem.h", "rpc.h", "rpcndr.h", "shellapi.h", "tapi.h", "winnetwk.h", "winver.h"}) CB_CHECK(std::ranges::find(names, name) != names.end());
    for (const std::string& name : names) CB_CHECK(shipped().text(name).has_value());
    const std::string windows = shipped().text("windows.h").value();
    for (const char* line : {"#define WM_PAINT 0xF", "typedef unsigned long DWORD;", "typedef int BOOL;"}) CB_CHECK(has(windows, line));
    CB_CHECK(windows.find("CreateWindowExA(") != std::string::npos);
    const std::string rpc = shipped().text("rpc.h").value() + shipped().text("rpcdce.h").value() + shipped().text("rpcndr.h").value();
    for (const char* line : {"typedef GUID UUID;", "typedef RPC_BINDING_HANDLE handle_t;", "#define RpcTryFinally __try {"}) CB_CHECK(has(rpc, line));
    CB_CHECK(rpc.find("UuidCreate(") != std::string::npos);
    CB_CHECK(!WindowsHeaders().text("windows.h"));
});

// A macro's parameter takes the place of every word like it, a structure's field too: point.x with a parameter x is no field any more.
// (tools/tests/windows_macros.cjs compares what the macros do with an SDK's.)
CB_TEST("symbols.windows_headers.no_macro_hides_a_field_behind_a_parameter", [] {
    const auto folders = symbols::prototypes::HeaderFolders::shipped(testing::data_path("..").lexically_normal());
    static const std::regex MACRO(R"(#define (\w+)\(([^)]+)\) (.*))"), FIELD(R"((?:\.|->)\s*(\w+))"), WORD(R"(\w+)");
    int macros = 0;
    std::string hidden;
    for (const WindowsHeaders& headers : {WindowsHeaders::read(folders), WindowsHeaders::read16(folders)})
        for (const std::string& name : headers.names()) {
            std::istringstream lines(headers.text(name).value());
            for (std::string line; std::getline(lines, line);) {
                std::smatch macro;
                if (!std::regex_match(line, macro, MACRO)) continue;
                ++macros;
                const std::string id = macro[1], parameters = macro[2], body = macro[3];
                if (id == "FIELD_OFFSET" || id == "FIELDOFFSET" || id == "CONTAINING_RECORD" || id == "NdrFieldOffset" || id == "V_UNION") continue;   // (a field's name is what they are given)
                std::set<std::string> given;
                for (std::sregex_iterator it(parameters.begin(), parameters.end(), WORD), end; it != end; ++it) given.insert(it->str());
                for (std::sregex_iterator it(body.begin(), body.end(), FIELD), end; it != end; ++it)
                    if (given.contains((*it)[1])) hidden += name + ": " + id + " has a parameter and a field " + (*it)[1].str() + "\n";
            }
        }
    CB_CHECK_EQ(hidden, std::string());
    CB_CHECK(macros > 400);
});

// In 16 bits a pointer without FAR or NEAR has the size of the memory model: GlobalLock lost its segment in the small one.
CB_TEST("symbols.windows_headers.every_pointer_of_a_16_bit_function_says_how_far_it_reaches", [] {
    const auto folders = symbols::prototypes::HeaderFolders::shipped(testing::data_path("..").lexically_normal());
    std::istringstream lines(fs::read_text(folders / "windows16.txt"));
    std::string bare;
    int functions = 0;
    for (std::string line; std::getline(lines, line);) {
        std::vector<std::string> cells;
        for (const std::string_view cell : text::split(text::trim(line, "\r\n"), '\t')) cells.emplace_back(cell);
        if (cells.size() < 8 || cells[0] != "F" || cells[6].empty()) continue;   // (without a DLL: the C library's, where the model decides)
        ++functions;
        for (std::size_t i = 2; i < cells.size(); i = i == 2 ? 8 : i + 2)
            if (cells[i].find('*') != std::string::npos && !std::regex_search(cells[i], std::regex("FAR|NEAR|_huge|__far|__near"))) bare += cells[1] + ": " + cells[i] + "\n";
    }
    CB_CHECK_EQ(bare, std::string());
    CB_CHECK(functions > 1500);
    const std::string windows = WindowsHeaders::read16(folders).text("windows.h").value();
    CB_CHECK(std::regex_search(windows, std::regex(R"(void FAR \* __far __pascal GlobalLock\()")));
    CB_CHECK(std::regex_search(windows, std::regex(R"(void NEAR \* __far __pascal LocalLock\()")));
});
