// Tests of the headers of Windows that are made from CodeBreaker's lists (symbols/windows_headers).
#include <algorithm>
#include <string>

#include "core/error.hpp"
#include "core/testing.hpp"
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

CB_TEST("symbols.windows_headers.the_shipped_lists", [] {
    const std::vector<std::string> names = shipped().names();
    for (const char* name : {"windows.h", "commctrl.h", "commdlg.h", "mmsystem.h", "shellapi.h", "tapi.h", "winnetwk.h", "winver.h"}) CB_CHECK(std::ranges::find(names, name) != names.end());
    for (const std::string& name : names) CB_CHECK(shipped().text(name).has_value());
    const std::string windows = shipped().text("windows.h").value();
    for (const char* line : {"#define WM_PAINT 0xF", "typedef unsigned long DWORD;", "typedef int BOOL;"}) CB_CHECK(has(windows, line));
    CB_CHECK(windows.find("CreateWindowExA(") != std::string::npos);
    CB_CHECK(!WindowsHeaders().text("windows.h"));
});
