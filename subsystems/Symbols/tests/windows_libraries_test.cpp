// The DLLs of Windows' functions, and the names a program's code asks the linker for.
#include "symbols/windows_libraries.hpp"

#include <algorithm>

#include "core/error.hpp"
#include "core/testing.hpp"
#include "knowledge/header_folders.hpp"

using namespace cb;
using symbols::windows_libraries::ImportedFunction;
using symbols::windows_libraries::WindowsLibraries;

CB_TEST("symbols.windows_libraries.arguments_count_as_they_lie_on_the_stack", [] {
    const WindowsLibraries all = WindowsLibraries::parse(
        "S\tPOINT\t8\t4\t0\t4\t-\tx\tLONG\t4\t4\t-\ty\tLONG\n"
        "P\tLPPOINT\tPOINT\n"
        "F\tInside\tBOOL\tstdcall\tWINAPI\twinuser.h\tuser32.dll\t\tLPPOINT\tp\tPOINT\tat\tWORD\tw\n"
        "F\tFormat\tint\tcdecl\tWINAPIV\twinuser.h\tUSER32.dll\t\tLPSTR\tout\t...\t\n"
        "F\tNumber\tHRESULT\tstdcall\tWINAPI\toleauto.h\toleaut32.dll\t\tdouble\td\tshort *\tout\n"
        "F\tPrint\tBOOL\tstdcall\tWINAPI\twinspool.h\twinspool.drv\t\n"
        "W\tGLdouble\t8\tgl.h\n"
        "F\tScale\tvoid\tstdcall\tAPIENTRY\tgl.h\topengl32.dll\t\tGLdouble\tx\tconst GLdouble *\tall\tGLfloat\tf\n"
        "F\tShares\tDWORD\tstdcall\tWINAPI\tlmshare.h\tnetapi32.dll\t\tLPTSTR\tserver\n"
        "F\tShares\tDWORD\tstdcall\tAPIENTRY\tsvrapi.h\tsvrapi.dll\t\tconst char *\tserver\tshort\tlevel\n"
        "F\tNowhere\tBOOL\tstdcall\tWINAPI\twinuser.h\t\t\n");
    CB_CHECK_EQ(all.functions("opengl32.lib").at(0).symbol(), "_Scale@16");
    CB_CHECK_EQ(all.functions("netapi32.lib").at(0).symbol(), "_Shares@4");
    CB_CHECK_EQ(all.functions("svrapi.lib").at(0).symbol(), "_Shares@8");
    CB_CHECK_THROWS_AS(FormatError, WindowsLibraries::parse("F\tA\tint\tstdcall\t\th\ta.dll\t\nF\tA\tint\tstdcall\t\th\ta.dll\t\n"));
    CB_CHECK_EQ(all.dll_of("USER32.LIB"), "user32.dll");
    CB_CHECK_EQ(all.dll_of("C:\\LIB\\winspool.lib"), "winspool.drv");
    CB_CHECK_EQ(all.dll_of("mine.lib"), "");
    const std::vector<ImportedFunction> user = all.functions("user32.lib");
    CB_CHECK_EQ(user.size(), 2u);
    if (user.size() != 2) return;
    CB_CHECK_EQ(user[0].symbol(), "_Format");
    CB_CHECK_EQ(user[1].symbol(), "_Inside@16");
    CB_CHECK_EQ(all.functions("oleaut32.lib").at(0).symbol(), "_Number@12");
    CB_CHECK_EQ(all.functions("winspool.lib").at(0).symbol(), "_Print@0");
});

CB_TEST("symbols.windows_libraries.uuid_lib_has_the_identifiers", [] {
    using symbols::windows_libraries::Identifier;
    const WindowsLibraries all = WindowsLibraries::parse("", "", "T\tULONG\ta.h\tunsigned long\nY\tIFirst\ta.h\t\t00000000-0000-0000-c000-000000000046\tULONG\tAddRef\t\nG\tCLSID_One\ta.h\t0000030b-0000-0000-c000-000000000046\n");
    CB_CHECK(all.identifiers("UUID.LIB") == (std::vector<Identifier>{{"IID_IFirst", "00000000-0000-0000-c000-000000000046"}, {"CLSID_One", "0000030b-0000-0000-c000-000000000046"}}));
    CB_CHECK(all.identifiers("ole32.lib").empty());
});

CB_TEST("symbols.windows_libraries.of_the_list_we_carry", [] {
    const WindowsLibraries all = WindowsLibraries::read(knowledge::HeaderFolders::shipped(testing::data_path("..").lexically_normal()));
    const auto has = [&](const char* library, const char* symbol) {
        const std::vector<ImportedFunction> f = all.functions(library);
        return std::ranges::any_of(f, [&](const ImportedFunction& one) { return one.symbol() == symbol; });
    };
    CB_CHECK(has("kernel32.lib", "_CreateFileA@28"));
    CB_CHECK(has("kernel32.lib", "_GetVersion@0"));
    CB_CHECK(has("user32.lib", "_PtInRect@12"));
    CB_CHECK(has("user32.lib", "_wsprintfA"));
    CB_CHECK(has("gdi32.lib", "_TextOutA@20"));
    CB_CHECK(has("oleaut32.lib", "_VarR8FromI4@8"));
    CB_CHECK(has("winspool.lib", "_OpenPrinterA@12"));
    CB_CHECK(has("opengl32.lib", "_glOrtho@48"));
    CB_CHECK(has("netapi32.lib", "_NetShareEnum@28"));
    CB_CHECK(has("svrapi.lib", "_NetShareEnum@24"));
    CB_CHECK(has("odbc32.lib", "_SQLConnect@28"));
});

CB_TEST("symbols.windows_libraries.in_16_bits_a_function_has_a_number", [] {
    const WindowsLibraries some = WindowsLibraries::parse("",
        "F\tGetVersion\tDWORD\tstdcall\tWINAPI\twindows.h\tKERNEL.3\t\n"
        "F\twsprintf\tint\tcdecl\tCDECL\twindows.h\tUSER.420\t\tLPSTR\tout\t...\t\n"
        "F\tFindText\tHWND\tstdcall\tWINAPI\tcommdlg.h\tCOMMDLG.11\t\tLPFINDREPLACE\tf\n"
        "X\t__AHSHIFT\tKERNEL.113\n");
    using symbols::windows_libraries::NumberedFunction;
    const std::vector<NumberedFunction> expected = {{"GETVERSION", "KERNEL", 3}, {"__AHSHIFT", "KERNEL", 113}, {"_wsprintf", "USER", 420}};
    CB_CHECK(some.functions16("LIBW.LIB") == expected);
    CB_CHECK_EQ(some.functions16("commdlg").size(), 1u);
    CB_CHECK(some.functions16("mine.lib").empty());
    CB_CHECK_THROWS_AS(FormatError, WindowsLibraries::parse("", "X\tName\tKERNEL\n"));

    const std::vector<NumberedFunction> all = WindowsLibraries::read(knowledge::HeaderFolders::shipped(testing::data_path("..").lexically_normal())).functions16("libw.lib");
    for (const NumberedFunction& wanted : {NumberedFunction{"INITTASK", "KERNEL", 91}, {"MESSAGEBOX", "USER", 1}, {"TEXTOUT", "GDI", 33}, {"_wsprintf", "USER", 420}})
        CB_CHECK(std::ranges::count(all, wanted) == 1);
});
