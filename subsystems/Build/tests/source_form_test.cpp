// Tests of the source form (build/source_form.hpp): the renames, which names are free, and the folder written from a build's
// link and its noted objects -- a hand-made build of two C pieces, an assembly piece and the data, with an import by number.
#include "build/module.hpp"
#include "build/nmake.hpp"
#include "build/source_form.hpp"

#include "core/fs.hpp"
#include "core/testing.hpp"

namespace {

using namespace cb;
namespace sf = cb::build::source_form;

bool sf_has(std::string_view text, std::string_view part) { return text.find(part) != std::string_view::npos; }

// DEFRAG's 2:00C4 begins as an exported function does and is not one: its C and its declaration lose the mark, another function's keep it.
CB_TEST("build.source_form.a_function_the_original_does_not_export_loses_its_mark", [] {
    std::string text = "LONG __cdecl16far __export sub_2_00C4(a1)\nint a1;\n{\n  return 0;\n}";
    std::string header = "LONG __cdecl16far __export sub_2_00C40();\nLONG __cdecl16far __export sub_2_00C4();\n";
    cb::build::module::not_exported(text, header, "sub_2_00C4");
    CB_CHECK_EQ(text, std::string("LONG __cdecl16far sub_2_00C4(a1)\nint a1;\n{\n  return 0;\n}"));
    CB_CHECK_EQ(header, std::string("LONG __cdecl16far __export sub_2_00C40();\nLONG __cdecl16far sub_2_00C4();\n"));
});

CB_TEST("build.source_form.retype_declarations", [] {
    std::string c = "int sub_1_0000(a1)\r\nint a1;\r\n{\r\n  int iVar1;\r\n  WORD iVar2;\r\n  int *piVar3;\r\n  iVar1 = 0;\r\n}\r\n";
    std::set<std::string> used;
    CB_CHECK_EQ(sf::retype_declarations(c, {{"a1", "HWND"}, {"iVar1", "HDC"}, {"piVar3", "HANDLE"}}, &used), std::size_t(2));
    CB_CHECK_EQ(c, std::string("int sub_1_0000(a1)\r\nHWND a1;\r\n{\r\n  HDC iVar1;\r\n  WORD iVar2;\r\n  int *piVar3;\r\n  iVar1 = 0;\r\n}\r\n"));
    CB_CHECK(used == (std::set<std::string>{"HDC", "HWND"}));
    std::string imports = "extern DWORD __far __pascal USER_66(WORD);\r\nextern DWORD __far __pascal USER_42(WORD, void __far *, int, DWORD);\r\n"
                          "extern DWORD __far __pascal GDI_1(WORD);\r\n";
    std::set<std::string> sdk_used;
    CB_CHECK_EQ(sf::sdk_import_declarations(imports, {{"USER_66", {"HDC", {"HWND"}}},
                                                      {"USER_42", {"VOID", {"HWND", "LPSTR", "char FAR *", "LONG"}}}}, &sdk_used),
                std::size_t(2));
    // (a result of one word stays the build's two: the compiler would keep a value in DX across the call)
    CB_CHECK_EQ(imports, std::string("extern DWORD __far __pascal USER_66(HWND);\r\nextern void __far __pascal USER_42(HWND, LPSTR, int, LONG);\r\n"
                                     "extern DWORD __far __pascal GDI_1(WORD);\r\n"));
    CB_CHECK(sdk_used == (std::set<std::string>{"HWND", "LPSTR"}));
    std::set<std::string> valued;
    sf::valued_calls("{\r\n  USER_42(a);\r\n  x = USER_66(b);\r\n  if (c) {\r\n    GDI_1(c);\r\n  }\r\n  return GDI_2(d);\r\n}\r\n",
                     {"USER_42", "USER_66", "GDI_1", "GDI_2"}, valued);
    CB_CHECK(valued == (std::set<std::string>{"GDI_2", "USER_66"}));
    std::string read_void = "extern DWORD __far __pascal USER_42(WORD);\r\n";
    CB_CHECK_EQ(sf::sdk_import_declarations(read_void, {{"USER_42", {"void", {"HWND"}}}}, nullptr, &valued), std::size_t(1));
    CB_CHECK_EQ(read_void, std::string("extern void __far __pascal USER_42(HWND);\r\n"));
    const std::set<std::string> read_42 = {"USER_42"};
    read_void = "extern DWORD __far __pascal USER_42(WORD);\r\n";
    sf::sdk_import_declarations(read_void, {{"USER_42", {"void", {"HWND"}}}}, nullptr, &read_42);
    CB_CHECK_EQ(read_void, std::string("extern DWORD __far __pascal USER_42(HWND);\r\n"));
    // the SDK's structures, and a byte array declared as one
    using symbols::windows_declarations::DeclaredStructure;
    const std::vector<DeclaredStructure> declared = {
        {"RECT", {{"int", "left"}, {"int", "top"}, {"int", "right"}, {"int", "bottom"}}},
        {"PAINTSTRUCT", {{"HDC", "hdc"}, {"BOOL", "fErase"}, {"RECT", "rcPaint"}, {"BOOL", "fRestore"}, {"BOOL", "fIncUpdate"}, {"BYTE", "rgbReserved", 16}}},
        {"X", {{"Unknown", "f"}}}};
    const auto structures = sf::sdk_structures(declared);
    CB_CHECK_EQ(structures.size(), std::size_t(2));
    CB_CHECK_EQ(structures.at("RECT").size, 8);
    CB_CHECK_EQ(structures.at("PAINTSTRUCT").size, 32);
    CB_CHECK_EQ(structures.at("PAINTSTRUCT").fields[2].offset, 4);
    std::set<std::string> struct_used;
    CB_CHECK_EQ(sf::sdk_structure_definition(structures.at("PAINTSTRUCT"), structures, &struct_used),
                std::string("typedef _Packed struct tagPAINTSTRUCT { HDC hdc; BOOL fErase; RECT rcPaint; BOOL fRestore; BOOL fIncUpdate; "
                            "BYTE rgbReserved[16]; } PAINTSTRUCT;"));
    CB_CHECK(struct_used == (std::set<std::string>{"BOOL", "HDC"}));
    const std::map<std::string, std::vector<std::string>> import_params = {{"GetClientRect", {"HWND", "LPRECT"}},
                                                                           {"BeginPaint", {"HWND", "LPPAINTSTRUCT"}}};
    std::string fn = "{\r\n  BYTE axStack_a [8];\r\n  BYTE axStack_2a [32];\r\n  BYTE axStack_e [8];\r\n"
                     "  GetClientRect(h,axStack_a);\r\n  x = (*(int *)((BYTE *)axStack_a + 0x4)) - (*(WORD *)axStack_a);\r\n"
                     "  (*(int *)((BYTE *)axStack_a + 0x6)) = 0;\r\n  BeginPaint(h, axStack_2a);\r\n  y = (*(int *)((BYTE *)axStack_2a + 0xa));\r\n"
                     "  GetClientRect(h,axStack_e);\r\n  z = axStack_e[1];\r\n}\r\n";
    std::map<std::string, std::string> structured;
    CB_CHECK_EQ(sf::structure_locals(fn, structures, import_params, &structured), std::size_t(2));
    CB_CHECK_EQ(fn, std::string("{\r\n  RECT axStack_a;\r\n  PAINTSTRUCT axStack_2a;\r\n  BYTE axStack_e [8];\r\n"
                                "  GetClientRect(h,&axStack_a);\r\n  x = axStack_a.right - (WORD)axStack_a.left;\r\n"
                                "  axStack_a.bottom = 0;\r\n  BeginPaint(h, &axStack_2a);\r\n  y = axStack_2a.rcPaint.bottom;\r\n"
                                "  GetClientRect(h,axStack_e);\r\n  z = axStack_e[1];\r\n}\r\n"));
    CB_CHECK(structured == (std::map<std::string, std::string>{{"axStack_a", "RECT"}, {"axStack_2a", "PAINTSTRUCT"}}));
    // (an array longer than the structure: the union keeps the frame's bytes)
    std::string longer = "{\r\n  BYTE axStack_c [10];\r\n  GetClientRect(h,axStack_c);\r\n  x = (*(int *)((BYTE *)axStack_c + 0x2));\r\n}\r\n";
    CB_CHECK_EQ(sf::structure_locals(longer, structures, import_params, nullptr), std::size_t(1));
    CB_CHECK_EQ(longer, std::string("{\r\n  union { RECT rc; BYTE frame[10]; } axStack_c;\r\n  GetClientRect(h,&axStack_c.rc);\r\n  x = axStack_c.rc.top;\r\n}\r\n"));
    // (a member of the frame's structure, passed by its address, its address as a number)
    std::string framed = "{\r\n  _Packed struct {\r\n  int aiStack_e [2];\r\n  } codebreaker_frame;\r\n  ClientToScreen(h,&codebreaker_frame.aiStack_e[0]);\r\n"
                         "  x = codebreaker_frame.aiStack_e[1];\r\n  sub_1_0000((int)codebreaker_frame.aiStack_e,((int)codebreaker_ss()));\r\n}\r\n";
    const std::map<std::string, std::vector<std::string>> point_params = {{"ClientToScreen", {"HWND", "LPPOINT"}}};
    const auto with_point = sf::sdk_structures(std::vector<DeclaredStructure>{{"POINT", {{"int", "x"}, {"int", "y"}}}});
    CB_CHECK_EQ(sf::structure_locals(framed, with_point, point_params, nullptr), std::size_t(1));
    CB_CHECK_EQ(framed, std::string("{\r\n  _Packed struct {\r\n  POINT aiStack_e;\r\n  } codebreaker_frame;\r\n  ClientToScreen(h,&codebreaker_frame.aiStack_e);\r\n"
                                    "  x = codebreaker_frame.aiStack_e.y;\r\n  sub_1_0000((int)&codebreaker_frame.aiStack_e,((int)codebreaker_ss()));\r\n}\r\n"));
    std::string h = "int __export F(int a1, int a2);\r\nint G(int a1);\r\nx = F(a1, a2);\r\nint FF(int a1);\r\n";
    CB_CHECK_EQ(sf::retype_prototype(h, "F", {{"a2", "HWND"}}), std::size_t(1));
    CB_CHECK_EQ(h, std::string("int __export F(int a1, HWND a2);\r\nint G(int a1);\r\nx = F(a1, a2);\r\nint FF(int a1);\r\n"));
    CB_CHECK_EQ(sf::sdk_type_definitions({"BOOL", "HWND"}),
                std::string("#ifndef _INC_WINDOWS\n/* the SDK's types the functions and the imports are declared with (windows.h's own, where it is included; a\n"
                            "   pointer to a structure the SDK declares is a far pointer to nothing here) */\n"
                            "typedef int BOOL;\ntypedef WORD HWND;\n#endif\n"));
});

CB_TEST("build.source_form.rename_identifiers", [] {
    const std::map<std::string, std::string> names = {{"KERNEL_18", "GlobalLock"}, {"sub_3_0488", "ReadHeader"}};
    // C: the name itself; the assembler and the linker: its decorated form
    CB_CHECK_EQ(sf::rename_identifiers("x = KERNEL_18(h); sub_3_0488();", names), std::string("x = GlobalLock(h); ReadHeader();"));
    CB_CHECK_EQ(sf::rename_identifiers("        extrn _KERNEL_18:far\n        call far ptr _KERNEL_18", names),
                std::string("        extrn _GlobalLock:far\n        call far ptr _GlobalLock"));
    CB_CHECK_EQ(sf::rename_identifiers("import _KERNEL_18 KERNEL.18", names), std::string("import _GlobalLock KERNEL.18"));
    // a longer identifier that holds one is not it
    CB_CHECK_EQ(sf::rename_identifiers("KERNEL_180 xKERNEL_18 KERNEL_18x __KERNEL_18", names), std::string("KERNEL_180 xKERNEL_18 KERNEL_18x __KERNEL_18"));
});

CB_TEST("build.source_form.free_renames", [] {
    std::set<std::string> taken;
    sf::identifiers_of("int2 GetVersion; KERNEL_18 KERNEL_3 KERNEL_4 KERNEL_5 sub_1 sub_2 OFFSET_X", taken);
    const std::map<std::string, std::string> wanted = {
        {"KERNEL_18", "GlobalLock"},    // free
        {"KERNEL_3", "getversion"},     // taken, without case (the assembler)
        {"KERNEL_4", "offset"},         // the assembler's word
        {"KERNEL_5", "_lopen"},         // free
        {"sub_1", "Twice"}, {"sub_2", "twice"},   // the second to a name already given
    };
    const std::map<std::string, std::string> got = sf::free_renames(wanted, taken);
    CB_CHECK_EQ(got.size(), std::size_t{3});
    CB_CHECK_EQ(got.at("KERNEL_18"), std::string("GlobalLock"));
    CB_CHECK_EQ(got.at("KERNEL_5"), std::string("_lopen"));
    CB_CHECK(got.contains("sub_1") != got.contains("sub_2"));
    // a structure's members are no names a local could clash with: p->hf, q.cb, the fields between a struct's braces
    std::set<std::string> used;
    sf::identifiers_of("typedef _Packed struct s_0010 { int hf; WORD cbOrig; } s_0010; _lclose(lpMem->hf); n = q . cb;", used);
    CB_CHECK(!used.contains("hf") && !used.contains("cbOrig") && !used.contains("cb"));
    CB_CHECK(used.contains("s_0010") && used.contains("lpMem") && used.contains("q") && used.contains("_lclose"));
});

// SYSDM's 7:2C3A: once a variable was declared HWND, the name hwnd counted as taken.
CB_TEST("build.source_form.a_typed_variable_is_named_too", [] {
    fs::ScopedTempDir dir("cb-source-form");
    const std::filesystem::path b = dir.path();
    fs::write_text(b / "m.h", "int sub_7_2C3A(int a1);\n");
    std::map<std::filesystem::path, build::functions::MadeObject> made;
    made[b / "s07/f0000.obj"] = {"wcc", {"-zq"}, "f0000.c", "#include \"m.h\"\n\nint sub_7_2C3A(a1)\nint a1;\n{\n  int iVar1;\n  iVar1 = GetDC(a1);\n  return iVar1;\n}\n", b / "s07"};
    sf::Input in;
    in.build_folder = b;
    in.module = "sysdm.cpl";
    in.link_lines = {"format windows dll", "name m.dll", "file s07/f0000.obj"};
    in.made = [&](const std::filesystem::path& p) -> std::optional<build::functions::MadeObject> {
        const auto it = made.find(p.lexically_normal());
        return it == made.end() ? std::nullopt : std::optional<build::functions::MadeObject>(it->second);
    };
    in.stem_function = {{"s07/f0000", "sub_7_2C3A"}};
    in.local_types = {{"sub_7_2C3A", {{"a1", "HWND"}, {"iVar1", "HDC"}}}};
    in.locals = {{"sub_7_2C3A", {{"a1", "hwnd"}, {"iVar1", "hdc"}}}};
    const sf::SourceForm f = sf::write(in);
    const std::string c = fs::read_text(f.folder / "s07/sub_7_2C3A.c");
    CB_CHECK(c.find("HWND hwnd;") != std::string::npos);
    CB_CHECK(c.find("HDC hdc;") != std::string::npos);
    CB_CHECK(c.find("hdc = GetDC(hwnd);") != std::string::npos);
});

CB_TEST("build.source_form.written_folder", [] {
    fs::ScopedTempDir dir("cb-source-form");
    const std::filesystem::path b = dir.path();
    fs::write_text(b / "m.h", "extern unsigned long __far __stdcall KERNEL_18();\nint sub_3_0488(void);\n");
    fs::write_text(b / "stub.exe", "MZ");
    const std::vector<std::string> lnk = {"format windows dll", "name m.dll", "libpath C:/somewhere/lib286/win", "option start='_sub_3_0488'",
                                          "file data.obj", "file s03/f0000.obj", "file s03/f0001.obj", "file asm/frame03_01.obj",
                                          "option stub=stub.exe", "import _KERNEL_18 KERNEL.18", "library clibm.lib"};
    std::map<std::filesystem::path, build::functions::MadeObject> made;
    made[b / "data.obj"] = {"wcc", {"-zq", "-nc=XCODE"}, "data.c", "#include \"m.h\"\n\nchar codebreaker_data_segment = 1;\n", b};
    made[b / "s03/f0000.obj"] = {"wcc", {"-zq", "-nt=CODE3"}, "f0000.c", "#include \"m.h\"\n\nint sub_3_0488(void)\n{\n  return KERNEL_18(1);\n}\n", b / "s03"};
    made[b / "s03/f0001.obj"] = {"wcc", {"-zq", "-nt=CODE3"}, "f0001.c", "#include \"m.h\"\n\nint WEP(void)\n{\n  return sub_3_0488();\n}\n", b / "s03", true};
    made[b / "asm/frame03_01.obj"] = {"wasm", {"-q", "-zcm"}, "asm/frame03_01.asm", "        extrn _KERNEL_18:far\nend\n", b};
    sf::Input in;
    in.build_folder = b;
    in.module = "ver.dll";
    in.link_lines = lnk;
    in.made = [&](const std::filesystem::path& p) -> std::optional<build::functions::MadeObject> {
        const auto it = made.find(p.lexically_normal());
        return it == made.end() ? std::nullopt : std::optional<build::functions::MadeObject>(it->second);
    };
    in.stem_function = {{"s03/f0000", "sub_3_0488"}, {"s03/f0001", "WEP"}};
    in.names = {{"KERNEL_18", "GlobalLock"}, {"sub_3_0488", "ReadHeader"}};
    in.carried = {"stub.exe"};
    const sf::SourceForm f = sf::write(in);
    CB_CHECK(f.missing.empty());
    CB_CHECK_EQ(f.c_files, std::size_t{3});
    CB_CHECK_EQ(f.asm_files, std::size_t{1});
    CB_CHECK_EQ(f.renamed.size(), std::size_t{2});
    const std::filesystem::path s = b / "source";
    CB_CHECK(sf_has(fs::read_text(s / "s03/ReadHeader.c"), "int ReadHeader(void)"));
    CB_CHECK(sf_has(fs::read_text(s / "s03/ReadHeader.c"), "return GlobalLock(1);"));
    CB_CHECK(sf_has(fs::read_text(s / "s03/WEP.c"), "return ReadHeader();"));
    CB_CHECK(sf_has(fs::read_text(s / "asm/frame03_01.asm"), "extrn _GlobalLock:far"));
    CB_CHECK(sf_has(fs::read_text(s / "m.h"), "__stdcall GlobalLock();"));
    CB_CHECK(std::filesystem::is_regular_file(s / "stub.exe"));
    const std::string link = fs::read_text(s / "m.lnk");
    CB_CHECK(!sf_has(link, "libpath"));   // (the makefile gives it, under %WATCOM%)
    CB_CHECK(sf_has(link, "file s03/ReadHeader.obj"));
    CB_CHECK(sf_has(link, "import _GlobalLock KERNEL.18"));
    CB_CHECK(sf_has(link, "option start='_ReadHeader'"));
    const std::string mk = fs::read_text(s / "makefile");
    CB_CHECK(sf_has(mk, "codebreaker link libpath $(%WATCOM)\\lib286\\win @m.lnk"));
    CB_CHECK(sf_has(mk, "codebreaker compile --target i86 -zq -nt=CODE3 -i=. -fo=s03\\ReadHeader.obj s03\\ReadHeader.c"));
    CB_CHECK(sf_has(mk, "codebreaker compile --target i86 --own-front -zq -nt=CODE3 -i=. -fo=s03\\WEP.obj s03\\WEP.c"));   // (by which compiler it was made)
    CB_CHECK(sf_has(mk, "wasm -q -zcm -fo=asm\\frame03_01.obj asm\\frame03_01.asm"));
    CB_CHECK(sf_has(mk, "codebreaker compile --target i86 -zq -nc=XCODE -fo=data.obj data.c"));
    CB_CHECK(!sf_has(mk, "C:/") && !sf_has(mk, "C:\\"));
});

// A module our own compiler built is made by our own nmake: no OpenWatcom in it.
CB_TEST("build.source_form.makefile_for_our_nmake", [] {
    const std::vector<sf::Rule> rules = {{"s03\\WEP.obj", {"s03\\WEP.c", "m.h"}, "codebreaker compile --target i86 --own-front -fo=s03\\WEP.obj s03\\WEP.c"}, {"data.obj", {"data.c"}, "codebreaker compile --target i86 --own-front -fo=data.obj data.c"}};
    const std::string mk = sf::makefile("ver.dll", rules, "lib286\\win", true);
    CB_CHECK(sf_has(mk, "objects = \\\n    s03\\WEP.obj \\\n    data.obj\n\nm.dll: $(objects) m.lnk\n    codebreaker link @m.lnk\n"));
    CB_CHECK(sf_has(mk, "\ns03\\WEP.obj: s03\\WEP.c m.h\n    codebreaker compile"));
    CB_CHECK(!sf_has(mk, "WATCOM") && !sf_has(mk, "wmake") && !sf_has(mk, "&"));
    // ... and our nmake reads it: it says what it would run, in the order of the objects
    const fs::ScopedTempDir dir("cb-own-form");
    fs::write_text(dir.path() / "makefile", mk);
    fs::write_text(dir.path() / "m.h", "\n");
    fs::write_text(dir.path() / "m.lnk", "\n");
    fs::write_text(dir.path() / "data.c", "\n");
    fs::write_text(dir.path() / "s03/WEP.c", "\n");
    std::string said;
    build::nmake::Surroundings around = build::nmake::Surroundings::of_this_process();
    around.folder = dir.path();
    around.out = around.err = [&](std::string_view text) { said += text; };
    CB_CHECK_EQ(build::nmake::run({"/nologo", "/n"}, around), 0);
    const std::size_t wep = said.find("-fo=s03\\WEP.obj"), data = said.find("-fo=data.obj"), link = said.find("codebreaker link @m.lnk");
    CB_CHECK(wep < data && data < link && link != std::string::npos);
});

CB_TEST("build.source_form.recovery_record", [] {
    sf::SourceForm form;
    form.renamed = {{"KERNEL_18", "GlobalLock"}, {"sub_3_1614", "_aFlshl"}};
    form.named_parameters = 1;
    form.parameters_named["VERQUERYVALUE"] = {{"a1", "lpuLen"}};
    sf::RecoveryInput in;
    in.module = "ver.dll";
    in.size = 9008;
    in.sha256 = "ab";
    in.units = {{"VERQUERYVALUE", 3, 0x943, true, ""}, {"sub_3_1614", 3, 0x1614, false, "written in assembly: argument in CX"}};
    in.import_of = {{"KERNEL_18", "KERNEL.18"}};
    in.sources = {{"KERNEL.18", "KERNEL's exports (krnl386.exe)"}, {"3:1614", "runtime library: C runtime"}};
    in.headers = {{"VERQUERYVALUE", "ver.h"}};
    const std::string md = sf::recovery(in, form);
    CB_CHECK(sf_has(md, "# ver.dll: recovery record"));
    CB_CHECK(sf_has(md, "2 functions: 1 rebuilt from C"));
    CB_CHECK(sf_has(md, "| _aFlshl | 3:1614 | assembly | written in assembly: argument in CX |"));
    CB_CHECK(sf_has(md, "| KERNEL.18 | GlobalLock | KERNEL's exports (krnl386.exe) |"));
    CB_CHECK(sf_has(md, "| sub_3_1614 | _aFlshl | runtime library: C runtime |"));
    CB_CHECK(sf_has(md, "| VERQUERYVALUE | ver.h | a1 = lpuLen |"));
});

CB_TEST("build.source_form.sdk_parameter_names", [] {
    // DWORD WINAPI GetFileResourceSize(LPCSTR lpszFileName, LPCSTR lpszResType, LPCSTR lpszResID, DWORD FAR* lpdwFileOffset):
    // Pascal, so the last is lowest (a1, a whole far pointer); the others came out of the decompiler as halves
    const std::string text = "int4 __stdcall16far __export GETFILERESOURCESIZE(a1,a3,a4,a5,a6,a7,a8)\nvoid __far *a1;\nint2 a3;\nint2 a4;\n"
                             "int2 a5;\nint2 a6;\nint2 a7;\nint2 a8;\n{\n  return a3;\n}\n";
    const std::vector<std::pair<std::string, std::string>> declared = {
        {"LPCSTR", "lpszFileName"}, {"LPCSTR", "lpszResType"}, {"LPCSTR", "lpszResID"}, {"DWORD FAR*", "lpdwFileOffset"}};
    const std::map<std::string, std::string> got = sf::sdk_parameter_names(text, "GETFILERESOURCESIZE", declared);
    CB_CHECK_EQ(got.size(), std::size_t{7});
    CB_CHECK_EQ(got.at("a1"), std::string("lpdwFileOffset"));
    CB_CHECK_EQ(got.at("a3"), std::string("lpszResID_off"));
    CB_CHECK_EQ(got.at("a4"), std::string("lpszResID_seg"));
    CB_CHECK_EQ(got.at("a8"), std::string("lpszFileName_seg"));
    // the same heading in the period's spelling the build writes
    const std::string period = "LONG __stdcall16far __export GETFILERESOURCESIZE(a1,a3,a4,a5,a6,a7,a8)\nvoid __far *a1;\nint a3;\nWORD a4;\n"
                               "int a5;\nint a6;\nint a7;\nint a8;\n{\n  return a3;\n}\n";
    CB_CHECK_EQ(sf::sdk_parameter_names(period, "GETFILERESOURCESIZE", declared).size(), std::size_t{7});
    // words that do not add up to the header's: nothing
    CB_CHECK(sf::sdk_parameter_names(text, "GETFILERESOURCESIZE", {{"LPCSTR", "lpszFileName"}}).empty());
    // a C-convention function: its order is not Pascal's
    CB_CHECK(sf::sdk_parameter_names("int2 __cdecl16far F(a1)\nint2 a1;\n{\n}\n", "F", {{"int", "x"}}).empty());
    CB_CHECK_EQ(sf::sdk_words("HWND").value_or(0), 1);
    CB_CHECK_EQ(sf::sdk_words("LPOFSTRUCT").value_or(0), 2);
    CB_CHECK_EQ(sf::sdk_words("void FAR*").value_or(0), 2);
    CB_CHECK(!sf::sdk_words("struct tagX").has_value());
});

}  // namespace
