#include "build/own_tools.hpp"

#include <filesystem>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "build/own_front.hpp"
#include "core/error.hpp"
#include "core/fs.hpp"
#include "core/process.hpp"
#include "core/sys.hpp"
#include "core/testing.hpp"
#include "core/testing_work.hpp"
#include "symbols/prototypes.hpp"
#include "symbols/windows_headers.hpp"

using namespace cb;
namespace own_tools = cb::build::own_tools;
using Words = std::vector<std::string>;

namespace {

std::filesystem::path empty_folder(std::string_view name) {
    const std::filesystem::path path = testing::work_path("own-tools-test") / name;
    std::error_code error;
    std::filesystem::remove_all(path, error);
    std::filesystem::create_directories(path);
    return path;
}

}  // namespace

CB_TEST("own_tools.the_two_linkers_are_told_apart", [] {
    const std::filesystem::path dir = empty_folder("told-apart");
    fs::write_text(dir / "watcom.lnk", "# a program\nsys nt\nfile a.obj\n");
    fs::write_text(dir / "link.rsp", "/OUT:a.exe\na.obj\n");
    const auto is = [&](const Words& words) { return own_tools::are_directives(words, dir); };
    CB_CHECK(is({"system", "dos", "file", "a.obj"}));
    CB_CHECK(is({"FIL", "a.obj"}));
    CB_CHECK(is({"option quiet", "file a.obj"}));
    CB_CHECK(is({"@watcom.lnk"}));
    CB_CHECK(is({"@watcom"}));
    CB_CHECK(!is({"@link.rsp"}));
    CB_CHECK(!is({"/nologo", "a.obj"}));
    CB_CHECK(!is({"-out:a.exe", "a.obj"}));
    CB_CHECK(!is({"file.obj"}));
    CB_CHECK(!is({"main+file;"}));
    CB_CHECK(!is({}));
});

CB_TEST("own_tools.the_target_stands_first", [] {
    const own_tools::Call plain = own_tools::call_of(Words{"/c", "a.c"});
    CB_CHECK(!plain.has_target && plain.target == build::Processor::i386 && plain.arguments == (Words{"/c", "a.c"}));
    const own_tools::Call dos = own_tools::call_of(Words{"--target", "i86", "/c", "a.c"});
    CB_CHECK(dos.has_target && dos.target == build::Processor::i86 && dos.arguments == (Words{"/c", "a.c"}));
    CB_CHECK_THROWS_AS(UsageError, own_tools::call_of(Words{"--target", "z80"}));
    CB_CHECK_THROWS_AS(UsageError, own_tools::call_of(Words{"--target"}));
});

CB_TEST("own_tools.a_library_from_source_to_program", [] {
    if (!own_tools::available()) return;       // (the build tools are not in this system's kernel)
    const std::filesystem::path dir = empty_folder("library");
    fs::write_text(dir / "a.c", "int twice(int a) { return a * 2; }\n");
    fs::write_text(dir / "b.c", "int twice(int);\nint start(void) { return twice(21); }\n");
    const auto run = [&](own_tools::Tool tool, const Words& words) { return own_tools::run(tool, build::Processor::i386, words, dir, {}); };
    CB_CHECK_EQ(run(own_tools::Tool::Compiler, {"/c", "/Zl", "a.c", "b.c"}).exit_code, 0);
    CB_CHECK_EQ(run(own_tools::Tool::Librarian, {"/out:a.lib", "a.obj"}).exit_code, 0);
    CB_CHECK_EQ(run(own_tools::Tool::Linker, {"/entry:start", "/subsystem:console", "/out:b.exe", "b.obj", "a.lib"}).exit_code, 0);
    CB_CHECK(std::filesystem::exists(dir / "b.exe"));
    fs::write_text(dir / "d.def", "LIBRARY D\nEXPORTS\n twice\n");
    CB_CHECK_EQ(run(own_tools::Tool::ImportLibrarian, {"d.lib", "d.def"}).exit_code, 0);
    CB_CHECK(std::filesystem::exists(dir / "d.lib"));
    CB_CHECK_EQ(run(own_tools::Tool::Linker, {"none.obj"}).exit_code, 9);       // (as LINK 2.50's)
});

// Exceptions, __try and a division of 8 bytes call routines that Microsoft has in its library. Without it they are ours.
CB_TEST("own_tools.a_program_links_without_microsofts_library", [] {
    if (!own_tools::available()) return;
    const std::filesystem::path dir = empty_folder("without-library");
    fs::write_text(dir / "a.cpp", "extern \"C\" void __stdcall ExitProcess(unsigned);\n"
                                  "int gone;\nstruct T { int n; T(int i) : n(i) {} T(const T& t) : n(t.n) {} ~T() { ++gone; } };\n"
                                  "void thrower() { T a(1); throw T(30); }\n"
                                  "int caught() { try { T b(2); thrower(); } catch (T& t) { return t.n + gone; } return 0; }\n"
                                  "int fault() { __try { *(volatile int*)0 = 1; } __except (1) { return 5; } return 0; }\n"
                                  "__int64 divided(__int64 a, __int64 b) { return a / b; }\n"
                                  "extern \"C\" void start() { ExitProcess(caught() + fault() + (int)divided(300000000000, 100000000000)); }\n");
    // What of Windows is called: functions of these names and arguments, for the librarian to see how they are called.
    std::string functions = "#define F(name, parameters) unsigned long __stdcall name parameters { return 0; }\n", names = "LIBRARY KERNEL32\nEXPORTS\n";
    for (const auto& [name, count] : std::vector<std::pair<std::string, int>>{{"ExitProcess", 1}, {"GetProcessHeap", 0}, {"HeapAlloc", 3}, {"HeapFree", 3}, {"RaiseException", 4}, {"RtlUnwind", 4},
                                                                              {"SetUnhandledExceptionFilter", 1}, {"TlsAlloc", 0}, {"TlsGetValue", 1}, {"TlsSetValue", 2}}) {
        std::string parameters = count == 0 ? "void" : "int a";
        for (int i = 1; i < count; ++i) parameters += ", int " + std::string(1, static_cast<char>('a' + i));
        functions += "F(" + name + ", (" + parameters + "))\n";
        names += " " + name + "\n";
    }
    fs::write_text(dir / "system.c", functions);
    fs::write_text(dir / "system.def", names);
    const auto run = [&](own_tools::Tool tool, const Words& words) { return own_tools::run(tool, build::Processor::i386, words, dir, {}); };
    CB_CHECK_EQ(run(own_tools::Tool::Compiler, {"/nologo", "/c", "/Zl", "system.c"}).exit_code, 0);
    CB_CHECK_EQ(run(own_tools::Tool::Librarian, {"/nologo", "/machine:ix86", "/def:system.def", "/out:system.lib", "system.obj"}).exit_code, 0);
    CB_CHECK_EQ(run(own_tools::Tool::Compiler, {"/nologo", "/c", "/GX", "/Zl", "a.cpp"}).exit_code, 0);
    const Words line = {"/nologo", "/entry:start", "/subsystem:console", "/out:a.exe", "a.obj", "system.lib"};
    const build::ToolOutcome linked = run(own_tools::Tool::Linker, line);
    CB_CHECK_EQ(linked.out, "");
    CB_CHECK_EQ(linked.exit_code, 0);
    if (sys::kWindows && linked.exit_code == 0) {
        process::ProcessSpec spec;
        spec.argv = {fs::to_text(dir / "a.exe")};
        CB_CHECK_EQ(process::run(spec).exit_code, 40u);     // 30 and the two that were gone, 5, 3
    }
    // The whole way from the source; and a name that nobody has is still said.
    std::filesystem::remove(dir / "a.exe");
    CB_CHECK_EQ(run(own_tools::Tool::Compiler, {"/nologo", "/GX", "/Zl", "a.cpp", "system.lib", "/link", "/entry:start", "/subsystem:console"}).exit_code, 0);
    CB_CHECK(std::filesystem::exists(dir / "a.exe"));
    fs::write_text(dir / "b.cpp", "void nowhere(); extern \"C\" void start() { try { nowhere(); } catch (int) {} }\n");
    CB_CHECK_EQ(run(own_tools::Tool::Compiler, {"/nologo", "/c", "/GX", "/Zl", "b.cpp"}).exit_code, 0);
    const build::ToolOutcome missing = run(own_tools::Tool::Linker, {"/nologo", "/entry:start", "/subsystem:console", "b.obj", "system.lib"});
    CB_CHECK(missing.exit_code != 0);
    CB_CHECK(missing.out.find("nowhere") != std::string::npos && missing.out.find("CxxFrameHandler") == std::string::npos);
});

// A program for Windows needs no SDK: the headers are made from CodeBreaker's lists. A header the program brings itself is the one that counts.
CB_TEST("own_tools.a_windows_program_needs_no_headers_of_microsofts", [] {
    if (!own_tools::available()) return;
    const std::filesystem::path dir = empty_folder("windows-headers");
    fs::write_text(dir / "a.c", "#define STRICT\n#include <windows.h>\n#include <commctrl.h>\n"
                                "typedef char is_40[sizeof(WNDCLASS) == 40 ? 1 : -1];\n"
                                "LRESULT CALLBACK handler(HWND window, UINT message, WPARAM w, LPARAM l) {\n"
                                "    PAINTSTRUCT paint;\n    HDC dc;\n"
                                "    switch (message) {\n"
                                "    case WM_PAINT:\n        dc = BeginPaint(window, &paint);\n        SetTextColor(dc, RGB(1, 2, 3));\n        EndPaint(window, &paint);\n        return 0;\n"
                                "    case WM_SIZE: return ListView_SetItemCount(window, LOWORD(l)), 0;\n"
                                "    }\n    return DefWindowProc(window, message, w, l);\n}\n"
                                "ATOM add(HINSTANCE instance) {\n    WNDCLASS c;\n    ZeroMemory(&c, sizeof c);\n    c.lpfnWndProc = handler;\n    c.hInstance = instance;\n"
                                "    c.hCursor = LoadCursor(NULL, IDC_ARROW);\n    c.lpszClassName = TEXT(\"A\");\n    return RegisterClass(&c);\n}\n");
    const auto run = [&](const Words& words) { return own_tools::run(own_tools::Tool::Compiler, build::Processor::i386, words, dir, {}); };
    for (const Words& words : {Words{"/nologo", "/c", "/W3", "/WX", "a.c"}, Words{"/nologo", "/c", "/W3", "/WX", "/DUNICODE", "a.c"}, Words{"/nologo", "/c", "/W3", "/WX", "/Tpa.c"}}) {
        const build::ToolOutcome made = run(words);
        CB_CHECK_EQ(made.out, "a.c\n");
        CB_CHECK_EQ(made.exit_code, 0);
    }
    // (windows.h has __try's names from excpt.h, and rpc.h as Windows' own has it)
    fs::write_text(dir / "c.c", "#include <windows.h>\n#include <rpcndr.h>\n"
                                "int read(int *from) {\n    __try {\n        return *from;\n    } __except (GetExceptionCode() == EXCEPTION_ACCESS_VIOLATION ? EXCEPTION_EXECUTE_HANDLER : EXCEPTION_CONTINUE_SEARCH) {\n        return -1;\n    }\n}\n"
                                "RPC_STATUS ask(handle_t server, UUID *made) {\n    RPC_STATUS status = RpcEpResolveBinding(server, NULL);\n"
                                "    RpcTryExcept\n        if (status == RPC_S_OK) status = UuidCreate(made);\n    RpcExcept(1)\n        status = RpcExceptionCode();\n    RpcEndExcept\n    return status;\n}\n");
    for (const Words& words : {Words{"/nologo", "/c", "/W3", "/WX", "c.c"}, Words{"/nologo", "/c", "/W3", "/WX", "/Tpc.c"}}) CB_CHECK_EQ(run(words).out, "c.c\n");
    // (the DDK's header for pictures drawn past GDI)
    fs::write_text(dir / "d.c", "#define STRICT\n#include <windows.h>\n#include <mmsystem.h>\n#include <dciman.h>\n"
                                "typedef char is_72[sizeof(DCISURFACEINFO) == 72 ? 1 : -1];\ntypedef char is_84[sizeof(DCIOFFSCREEN) == 84 ? 1 : -1];\n"
                                "int open(HDC *dc, LPDCISURFACEINFO *made) {\n    *dc = DCIOpenProvider();\n    return *dc ? DCICreatePrimary(*dc, made) : DCI_FAIL_UNSUPPORTED;\n}\n"
                                "DWORD format(void) {\n    return YUY2;\n}\n");
    for (const Words& words : {Words{"/nologo", "/c", "/W3", "/WX", "d.c"}, Words{"/nologo", "/c", "/W3", "/WX", "/Tpd.c"}}) CB_CHECK_EQ(run(words).out, "d.c\n");
    fs::write_text(dir / "windows.h", "#error mine\n");
    CB_CHECK(run({"/nologo", "/c", "/I.", "a.c"}).out.find("mine") != std::string::npos);
    fs::write_text(dir / "b.c", "#include <nowhere.h>\n");
    CB_CHECK(run({"/nologo", "/c", "b.c"}).out.find("C1083") != std::string::npos);
});

// The same for 16 bits, to the program's end: Windows' headers for the compiler, libw.lib for the linker. (Windows no longer runs it: its file is read.)
CB_TEST("own_tools.a_16_bit_windows_program_needs_nothing_of_microsofts", [] {
    if (!own_tools::available()) return;
    const std::filesystem::path dir = empty_folder("windows-16");
    fs::write_text(dir / "a.c", "#define STRICT\n#include <windows.h>\n#include <commdlg.h>\nint _acrtused;\n"
                                "typedef char is_26[sizeof(WNDCLASS) == 26 ? 1 : -1];\ntypedef char is_18[sizeof(MSG) == 18 ? 1 : -1];\ntypedef char is_72[sizeof(OPENFILENAME) == 72 ? 1 : -1];\n"
                                "LRESULT CALLBACK _export handler(HWND window, UINT message, WPARAM w, LPARAM l) {\n"
                                "    PAINTSTRUCT paint;\n"
                                "    if (message == WM_PAINT) {\n        SetTextColor(BeginPaint(window, &paint), RGB(1, 2, 3));\n        EndPaint(window, &paint);\n        return 0;\n    }\n"
                                "    return DefWindowProc(window, message, w, l);\n}\n"
                                "int PASCAL WinMain(HINSTANCE instance, HINSTANCE before, LPSTR line, int show) {\n    static WNDCLASS c;\n    MSG message;\n"
                                "    c.lpfnWndProc = handler;\n    c.hInstance = instance;\n    c.hIcon = LoadIcon(NULL, IDI_APPLICATION);\n    c.lpszClassName = \"A\";\n"
                                "    if (!before && !RegisterClass(&c)) return 1;\n    ShowWindow(CreateWindow(\"A\", line, WS_OVERLAPPEDWINDOW, 0, 0, 9, 9, NULL, NULL, instance, NULL), show);\n"
                                "    while (GetMessage(&message, NULL, 0, 0)) DispatchMessage(&message);\n    return (int)message.wParam;\n}\n");
    fs::write_text(dir / "d.c", "#include <windows.h>\n#include <mmsystem.h>\n#include <dciman.h>\n"
                                "typedef char is_72[sizeof(DCISURFACEINFO) == 72 ? 1 : -1];\ntypedef char is_34[sizeof(RGNDATA) == 34 ? 1 : -1];\n"
                                "int open(HDC FAR *dc, LPDCISURFACEINFO FAR *made) {\n    *dc = DCIOpenProvider();\n    return *dc ? DCICreatePrimary(*dc, made) : DCI_FAIL_UNSUPPORTED;\n}\n"
                                "DWORD format(void) {\n    return mmioFOURCC('W', 'A', 'V', 'E') ^ YUY2;\n}\n");
    fs::write_text(dir / "start.asm", ".model small, pascal\n.386\nextrn INITTASK:far, WAITEVENT:far, INITAPP:far, WINMAIN:near\n.stack 1400h\n.data\ndb 16 dup (0)\n.code\n"
                                      "start:\n    call INITTASK\n    push di\n    push si\n    push es\n    push bx\n    push dx\n    push 0\n    call WAITEVENT\n    push di\n    call INITAPP\n"
                                      "    call WINMAIN\n    mov ah, 4Ch\n    int 21h\nend start\n");
    fs::write_text(dir / "a.def", "NAME A\nEXETYPE WINDOWS\nCODE PRELOAD MOVEABLE\nDATA PRELOAD MOVEABLE MULTIPLE\nHEAPSIZE 1024\n");
    const auto run = [&](own_tools::Tool tool, const Words& words) { return own_tools::run(tool, build::Processor::i86, words, dir, {{"LIB", ""}, {"INCLUDE", ""}}); };
    const build::ToolOutcome compiled = run(own_tools::Tool::Compiler, {"/nologo", "/c", "/W3", "/WX", "/Zl", "/Gs", "/GA", "a.c"});
    CB_CHECK_EQ(compiled.out, "a.c\n");
    CB_CHECK_EQ(run(own_tools::Tool::Compiler, {"/nologo", "/c", "/W3", "/WX", "d.c"}).out, "d.c\n");
    CB_CHECK_EQ(compiled.exit_code, 0);
    CB_CHECK_EQ(run(own_tools::Tool::Assembler, {"/nologo", "/c", "start.asm"}).exit_code, 0);
    const build::ToolOutcome made = run(own_tools::Tool::Linker, {"/nologo", "/nod", "start.obj a.obj,a.exe,nul,libw.lib,a.def;"});
    CB_CHECK_EQ(made.out, "");
    CB_CHECK_EQ(made.exit_code, 0);
    const Bytes image = fs::read_file(dir / "a.exe");
    const std::string bytes(image.begin(), image.end());
    CB_CHECK(bytes.find("NE") != std::string::npos && bytes.find("\4USER") != std::string::npos && bytes.find("\3GDI") != std::string::npos);
    fs::write_text(dir / "b.c", "#include <stdio.h>\n");   // (the C library's headers are there as well)
    CB_CHECK_EQ(run(own_tools::Tool::Compiler, {"/nologo", "/c", "b.c"}).exit_code, 0);
});

// No library of Microsoft's is given: the link gets the import libraries it asks for made from our list, and a library of the program's own goes first.
CB_TEST("own_tools.a_windows_program_needs_no_import_libraries_of_microsofts", [] {
    if (!own_tools::available()) return;       // (the build tools are not in this system's kernel)
    const std::filesystem::path dir = empty_folder("import-libraries");
    fs::write_text(dir / "a.c", "#include <windows.h>\n"
                                "void start(void) {\n    char text[20];\n    DWORD done;\n    int length = wsprintfA(text, \"%d left\\n\", lstrlenA(\"four\"));\n"
                                "    WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), text, length, &done, NULL);\n    ExitProcess(3);\n}\n");
    const auto run = [&](own_tools::Tool tool, const Words& words) { return own_tools::run(tool, build::Processor::i386, words, dir, {{"LIB", ""}, {"INCLUDE", ""}}); };
    CB_CHECK_EQ(run(own_tools::Tool::Compiler, {"/nologo", "/c", "/Zl", "a.c"}).exit_code, 0);
    const build::ToolOutcome made = run(own_tools::Tool::Linker, {"/nologo", "/subsystem:console", "/entry:start", "a.obj", "kernel32.lib", "user32.lib"});
    CB_CHECK_EQ(made.out, "");
    CB_CHECK_EQ(made.exit_code, 0);
    if (sys::kWindows) {
        const process::ProcessResult ran = process::run({.argv = {fs::to_text(dir / "a.exe")}, .cwd = dir});
        CB_CHECK_EQ(ran.exit_code, 3u);
        CB_CHECK_EQ(std::string(ran.out.begin(), ran.out.end()), "4 left\n");
    }
    CB_CHECK(run(own_tools::Tool::Linker, {"/nologo", "/entry:start", "a.obj", "nowhere.lib"}).out.find("LNK1104") != std::string::npos);
});

// An ordinary C program, and nothing else: headers, C library and import library are CodeBreaker's.
// windows.h has OLE where the Windows 95 SDK's has it, and leaves it out where that does.
CB_TEST("own_tools.windows_h_has_ole_unless_it_is_told_not_to", [] {
    if (!own_tools::available()) return;
    const std::filesystem::path dir = empty_folder("windows-ole");
    const std::string mine = "typedef int IStream, BSTR, IID;\n";   // (names of OLE's: refused where windows.h has them)
    for (const auto& [defined, has_ole] : {std::pair{"", true}, std::pair{"#define WIN32_LEAN_AND_MEAN\n", false}, std::pair{"#define NOGDI\n", false},
                                           std::pair{"#define WIN32_LEAN_AND_MEAN\n#define INC_OLE2\n", true}}) {
        fs::write_text(dir / "a.c", std::string(defined) + "#include <windows.h>\n" + mine);
        const build::ToolOutcome made = own_tools::run(own_tools::Tool::Compiler, build::Processor::i386, {"/nologo", "/c", "a.c"}, dir, {{"LIB", ""}, {"INCLUDE", ""}});
        CB_CHECK_EQ(made.out.find("error") != std::string::npos, has_ole);
    }
});

// OLE's headers and the identifiers of uuid.lib: Windows itself is asked for an interface by them.
CB_TEST("own_tools.an_ole_program_needs_nothing_of_microsofts", [] {
    if (!own_tools::available()) return;
    const std::filesystem::path dir = empty_folder("ole");
    const std::string head = "#define COBJMACROS\n#include <windows.h>\n#include <ole2.h>\nvoid __cdecl start(void) {\n    IStream *made;\n    IUnknown *asked;\n    ULONG written = 0;\n"
                             "    if (FAILED(CreateStreamOnHGlobal(NULL, TRUE, &made))) ExitProcess(100);\n";
    fs::write_text(dir / "a.c", head + "    if (IStream_QueryInterface(made, &IID_IStream, (void **)&asked) != S_OK) ExitProcess(101);\n"
                                       "    if (IUnknown_QueryInterface(asked, &IID_IMoniker, (void **)&asked) != E_NOINTERFACE) ExitProcess(102);\n"
                                       "    IStream_Write(made, \"four\", 4, &written);\n    ExitProcess(written + IStream_Release(made));\n}\n");
    fs::write_text(dir / "b.cpp", "extern \"C\" void __cdecl start(void);\n" + head +
                                      "    if (made->QueryInterface(IID_IStream, (void **)&asked) != S_OK) ExitProcess(101);\n    if (asked->Release() != 1) ExitProcess(102);\n"
                                      "    made->Write(\"four\", 4, &written);\n    ExitProcess(written + made->Release());\n}\n"
                                      "class Mine : public IPersist {\npublic:\n    STDMETHOD(QueryInterface)(REFIID, void **) { return E_NOINTERFACE; }\n    STDMETHOD_(ULONG, AddRef)() { return 2; }\n"
                                      "    STDMETHOD_(ULONG, Release)() { return 1; }\n    STDMETHOD(GetClassID)(CLSID *id) { *id = CLSID_NULL; return S_OK; }\n};\nMine mine;\nIPersist *known = &mine;\n");
    const auto run = [&](own_tools::Tool tool, const Words& words) { return own_tools::run(tool, build::Processor::i386, words, dir, {{"LIB", ""}, {"INCLUDE", ""}}); };
    for (const auto& [source, object, expected] : {std::tuple{"a.c", "a.obj", 5u}, std::tuple{"b.cpp", "b.obj", 4u}}) {
        const build::ToolOutcome compiled = run(own_tools::Tool::Compiler, {"/nologo", "/c", "/W3", "/WX", "/Zl", source});
        CB_CHECK_EQ(compiled.out, std::string(source) + "\n");
        const build::ToolOutcome made = run(own_tools::Tool::Linker, {"/nologo", "/subsystem:console", "/entry:start", "/out:o.exe", object, "kernel32.lib", "ole32.lib", "uuid.lib"});
        CB_CHECK_EQ(made.out, "");
        if (!sys::kWindows) continue;
        const process::ProcessResult ran = process::run({.argv = {fs::to_text(dir / "o.exe")}, .cwd = dir});
        CB_CHECK_EQ(ran.exit_code, expected);
    }
});

CB_TEST("own_tools.a_c_program_needs_nothing_of_microsofts", [] {
    if (!own_tools::available()) return;       // (the build tools are not in this system's kernel)
    const std::filesystem::path dir = empty_folder("c-library");
    fs::write_text(dir / "a.c", "#include <math.h>\n#include <stdio.h>\n#include <stdlib.h>\n#include <string.h>\n"
                                "int main(int count, char **words) {\n    double value = atof(\"2.5\");\n    char *text = strdup(\"text\");\n"
                                "    printf(\"%d %s %.3f %ld\\n\", count, text, value / 3, (long)(value * 4));\n    free(text);\n    return 7;\n}\n");
    const auto run = [&](own_tools::Tool tool, const Words& words) { return own_tools::run(tool, build::Processor::i386, words, dir, {{"LIB", ""}, {"INCLUDE", ""}}); };
    const auto runs = [&] {
        const process::ProcessResult ran = process::run({.argv = {fs::to_text(dir / "a.exe")}, .cwd = dir});
        CB_CHECK_EQ(ran.exit_code, 7u);
        CB_CHECK_EQ(std::string(ran.out.begin(), ran.out.end()), "1 text 0.833 10\r\n");
        std::filesystem::remove(dir / "a.exe");
    };
    for (const char* library : {"/ML", "/MT", "/MD", "/MLd", "/MTd", "/MDd"}) {
        const build::ToolOutcome made = run(own_tools::Tool::Compiler, {"/nologo", library, "a.c"});
        CB_CHECK_EQ(made.out, "a.c\n");
        CB_CHECK_EQ(made.exit_code, 0);
        if (sys::kWindows) runs();
    }
    // Without /nologo it is said, in one line.
    CB_CHECK_EQ(run(own_tools::Tool::Compiler, {"/c", "a.c"}).out, "a.c\n");
    const build::ToolOutcome linked = run(own_tools::Tool::Linker, {"a.obj"});
    CB_CHECK_EQ(linked.out, "CodeBreaker's C library is used\n");
    if (sys::kWindows) runs();

    // Objects made for the DLL of Microsoft's (its headers say dllimport): they ask for addresses.
    fs::write_text(dir / "b.c", "__declspec(dllimport) int printf(const char *, ...);\n__declspec(dllimport) extern char **_environ;\n__declspec(dllimport) extern char **environ;\n"
                                "int main(void) { printf(\"%d\\n\", _environ != 0 && _environ == environ); return 7; }\n");
    CB_CHECK_EQ(run(own_tools::Tool::Compiler, {"/nologo", "/MD", "b.c"}).out, "b.c\n");
    if (sys::kWindows) {
        const process::ProcessResult ran = process::run({.argv = {fs::to_text(dir / "b.exe")}, .cwd = dir});
        CB_CHECK_EQ(std::string(ran.out.begin(), ran.out.end()), "1\r\n");
    }

    // A program and a DLL built so have each a library of their own: the DLL frees what it allocated, and its first file has the same place in its table. Each thread has its own_one.
    fs::write_text(dir / "two.c", "#include <stdio.h>\n#include <stdlib.h>\n#include <string.h>\nstatic __declspec(thread) int own_one = 7;\n__declspec(dllexport) int shared = 40;\n"
                                  "__declspec(dllexport) char *give(const char *text) { ++own_one; return _strdup(text); }\n"
                                  "__declspec(dllexport) int take(char *text) { free(text); return own_one; }\n"
                                  "__declspec(dllexport) int place(void) { FILE *f = fopen(\"two.txt\", \"w\"); const int at = f - stdin; fclose(f); return at; }\n");
    fs::write_text(dir / "one.c", "#include <process.h>\n#include <stdio.h>\n__declspec(dllimport) unsigned long __stdcall WaitForSingleObject(void *handle, unsigned long time);\n"
                                  "__declspec(dllimport) extern int shared;\n__declspec(dllimport) char *give(const char *text);\n__declspec(dllimport) int take(char *text);\n__declspec(dllimport) int place(void);\n"
                                  "static unsigned __stdcall run(void *to) { *(int *)to = take(give(\"thread\")); return 0; }\n"
                                  "int main(void) {\n    FILE *f = fopen(\"one.txt\", \"w\");\n    char *text = give(\"of the DLL\");\n    int other;\n    give(\"once more\");\n"
                                  "    WaitForSingleObject((void *)_beginthreadex(0, 0, run, &other, 0, 0), 0xffffffff);\n"
                                  "    printf(\"%s %d %d\", text, ++shared, f - stdin == place());\n    printf(\" %d %d\\n\", take(text), other);\n    return 0;\n}\n");
    CB_CHECK_EQ(run(own_tools::Tool::Compiler, {"/nologo", "/MD", "/LD", "two.c"}).exit_code, 0);
    CB_CHECK_EQ(run(own_tools::Tool::Compiler, {"/nologo", "/MD", "one.c", "two.lib"}).out, "one.c\n");
    if (sys::kWindows) {
        const process::ProcessResult ran = process::run({.argv = {fs::to_text(dir / "one.exe")}, .cwd = dir});
        CB_CHECK_EQ(std::string(ran.out.begin(), ran.out.end()), "of the DLL 41 1 9 8\r\n");
    }

    // What is not a C library stays missing, and so does a name that no library has; a program that wants none gets none.
    fs::write_text(dir / "c.c", "int nowhere(void);\nint main(void) { return nowhere(); }\n");
    CB_CHECK(run(own_tools::Tool::Compiler, {"/nologo", "a.c", "/link", "mylib.lib"}).out.find("\"mylib.lib\"") != std::string::npos);
    CB_CHECK(run(own_tools::Tool::Compiler, {"/nologo", "a.c", "/link", "none\\libc.lib"}).exit_code != 0);
    const std::string missing = run(own_tools::Tool::Compiler, {"/nologo", "c.c"}).out;
    CB_CHECK(missing.find("LNK2001") != std::string::npos && missing.find("nowhere") != std::string::npos && missing.find("mainCRTStartup") == std::string::npos);
    CB_CHECK(run(own_tools::Tool::Compiler, {"/nologo", "a.c", "/link", "/nodefaultlib"}).out.find("_printf") != std::string::npos);
    // The program's own library of that name is the one.
    fs::write_text(dir / "own.c", "int printf(const char *text, ...) { return 0; }\nvoid mainCRTStartup(void) {}\n");
    CB_CHECK_EQ(run(own_tools::Tool::Compiler, {"/nologo", "/c", "/Zl", "own.c"}).exit_code, 0);
    CB_CHECK_EQ(run(own_tools::Tool::Librarian, {"/nologo", "/out:libc.lib", "own.obj"}).exit_code, 0);
    const std::string partly = run(own_tools::Tool::Compiler, {"/nologo", "a.c"}).out;
    CB_CHECK(partly.find("\"_atof\"") != std::string::npos && partly.find("\"__strdup\"") != std::string::npos && partly.find("\"_strdup\"") == std::string::npos);
});

// An object of `codebreaker compile`, linked with directives: it asks for a C library, and that has a start and needs Windows' libraries.
CB_TEST("own_tools.directives_find_our_c_library", [] {
    if (!own_tools::available() || !sys::kWindows) return;
    const std::filesystem::path dir = empty_folder("directives");
    const fs::ScopedEnv no_other_headers("INCLUDE", "");
    const auto compiled = [&](const std::string& name, const std::string& text) {
        fs::write_text(dir / (name + ".c"), text);
        const build::ToolOutcome made = build::own_front::compile_alone(build::Processor::i386, Words{"-zq", "-fo=" + name + ".obj", name + ".c"}, dir);
        CB_CHECK_EQ(made.out + made.err, "");
    };
    const auto linked = [&](const Words& words) { return own_tools::link_directives(words, dir, {{"LIB", ""}}); };
    const auto output = [&](const std::string& program) {
        const process::ProcessResult ran = process::run({.argv = {fs::to_text(dir / program)}, .cwd = dir});
        std::string text(ran.out.begin(), ran.out.end());
        std::erase(text, '\r');
        return text + std::to_string(ran.exit_code);
    };
    compiled("a", "#include <stdio.h>\n#include <string.h>\nint main(void) { printf(\"%s %d\\n\", \"seven\", (int)strlen(\"seven\")); return 3; }\n");
    const build::ToolOutcome a = linked({"system", "nt", "file", "a.obj", "name", "a.exe"});
    CB_CHECK_EQ(a.err, "");
    CB_CHECK_EQ(a.exit_code, 0);
    CB_CHECK_EQ(output("a.exe"), "seven 5\n3");
    // It has a start also when it calls nothing.
    compiled("b", "int main(void) { return 5; }\n");
    fs::write_text(dir / "b.lnk", "# all of it\nsystem nt option quiet\nfile 'b.obj'\nname b.exe\n");
    const build::ToolOutcome b = linked({"@b.lnk"});
    CB_CHECK_EQ(b.out + b.err, "");
    CB_CHECK_EQ(output("b.exe"), "5");
    // @b is b.lnk, for the linker and for who asks whether these are directives at all.
    std::filesystem::remove(dir / "b.exe");
    const Words short_name{"@b"};
    CB_CHECK(own_tools::are_directives(short_name, dir));
    const build::ToolOutcome again = linked(short_name);
    CB_CHECK_EQ(again.out + again.err, "");
    CB_CHECK_EQ(output("b.exe"), "5");
    // A library that is there goes first, also by that name; and what nobody has stays missing.
    const auto tool = [&](own_tools::Tool which, const Words& words) { CB_CHECK_EQ(own_tools::run(which, build::Processor::i386, words, dir, {{"LIB", ""}, {"INCLUDE", ""}}).exit_code, 0); };
    fs::write_text(dir / "mine.c", "int printf(const char *text, ...) { return 0; }\nint strlen(const char *text) { return 0; }\nvoid mainCRTStartup(void) {}\n");
    tool(own_tools::Tool::Compiler, {"/nologo", "/c", "/Zl", "mine.c"});
    std::filesystem::create_directories(dir / "mine");
    tool(own_tools::Tool::Librarian, {"/nologo", "/out:mine\\libc.lib", "mine.obj"});
    const build::ToolOutcome mine = linked({"system nt option quiet libpath mine file a.obj name mine.exe"});
    CB_CHECK_EQ(mine.out + mine.err, "");
    CB_CHECK(std::filesystem::file_size(dir / "mine.exe") < std::filesystem::file_size(dir / "a.exe"));
    compiled("c", "int nowhere(void);\nint main(void) { return nowhere(); }\n");
    const build::ToolOutcome c = linked({"system nt library other.lib file c.obj name c.exe"});
    CB_CHECK_EQ(c.exit_code, 1);
    CB_CHECK(c.err.find("the library other.lib is not there") != std::string::npos && c.err.find("nothing has the name _nowhere") != std::string::npos);
    CB_CHECK(c.err.find("LIBC") == std::string::npos);
});

// The start follows from the function that the program begins with: here those whose words are of wide characters.
CB_TEST("own_tools.directives_find_the_start_of_wide_programs", [] {
    if (!own_tools::available() || !sys::kWindows) return;
    const std::filesystem::path dir = empty_folder("directives-wide");
    const std::pair<std::string, std::string> programs[] = {
        {"wmain", "#include <stdlib.h>\nint wmain(int count, wchar_t **words) { return words == __wargv && words[count - 1][0] == 0x101 ? 40 + count : 1; }\n"},
        {"wwinmain", "#include <stdlib.h>\nint __stdcall wWinMain(void *program, void *before, wchar_t *line, int show) { return line[0] == 0x101 ? 40 + __argc : 1; }\n"}};
    for (const auto& [name, text] : programs) {
        fs::write_text(dir / (name + ".c"), text);
        CB_CHECK_EQ(own_tools::run(own_tools::Tool::Compiler, build::Processor::i386, {"/nologo", "/c", name + ".c"}, dir, {{"LIB", ""}, {"INCLUDE", ""}}).exit_code, 0);
        const build::ToolOutcome made = own_tools::link_directives(Words{"system", "nt", "option", "quiet", "file", name + ".obj", "name", name + ".exe"}, dir, {{"LIB", ""}});
        CB_CHECK_EQ(made.out + made.err, "");
        CB_CHECK_EQ(process::run({.argv = {fs::to_text(dir / (name + ".exe")), "\xc4\x81"}, .cwd = dir}).exit_code, 42u);
    }
});

// The C library calls the constructors that stand between .CRT$XCA and .CRT$XCZ: directives put the parts of a section in the order of their names, too.
CB_TEST("own_tools.directives_call_constructors", [] {
    if (!own_tools::available() || !sys::kWindows) return;
    const std::filesystem::path dir = empty_folder("directives-constructors");
    fs::write_text(dir / "a.cpp", "extern \"C\" int printf(const char *, ...);\nstruct A { int v; A(int x) : v(x) { printf(\"begin %d\\n\", v); } ~A() { printf(\"end %d\\n\", v); } };\n"
                                  "__declspec(thread) int own = 4;\nA one(1);\nA two(2);\nint main() { return one.v * 100 + two.v * 10 + own; }\n");
    fs::write_text(dir / "b.cpp", "extern \"C\" int printf(const char *, ...);\nstruct B { B() { printf(\"other\\n\"); } } three;\n");
    CB_CHECK_EQ(own_tools::run(own_tools::Tool::Compiler, build::Processor::i386, {"/nologo", "/c", "a.cpp", "b.cpp"}, dir, {{"LIB", ""}, {"INCLUDE", ""}}).exit_code, 0);
    const build::ToolOutcome made = own_tools::link_directives(Words{"system", "nt", "option", "quiet", "file", "a.obj", "file", "b.obj", "name", "a.exe"}, dir, {{"LIB", ""}});
    CB_CHECK_EQ(made.out + made.err, "");
    const process::ProcessResult ran = process::run({.argv = {fs::to_text(dir / "a.exe")}, .cwd = dir});
    std::string text(ran.out.begin(), ran.out.end());
    std::erase(text, '\r');
    CB_CHECK_EQ(text, "begin 1\nbegin 2\nother\nend 2\nend 1\n");
    CB_CHECK_EQ(ran.exit_code, 124u);
});

// Each header of Windows that CodeBreaker writes compiles where it is the first and only one: print.h of 16 bits did not, and nothing said so.
CB_TEST("own_tools.every_header_of_windows_compiles_alone", [] {
    if (!own_tools::available()) return;
    using symbols::windows_headers::WindowsHeaders;
    const auto lists = symbols::prototypes::HeaderFolders::shipped(testing::data_path("..").lexically_normal());
    for (const auto target : {build::Processor::i86, build::Processor::i386}) {
        const bool is_16 = target == build::Processor::i86;
        const std::filesystem::path dir = empty_folder(is_16 ? "headers-alone-16" : "headers-alone-32");
        std::vector<std::string> arguments = {"/nologo", "/c", "/W1"};
        const std::vector<std::string> names = (is_16 ? WindowsHeaders::read16(lists) : WindowsHeaders::read(lists)).names();
        CB_CHECK(names.size() > 10);
        for (const std::string& name : names) {
            const std::string file = name.substr(0, name.find('.')) + ".c";
            fs::write_text(dir / file, "#include <" + name + ">\nint x;\n");
            arguments.push_back(file);
        }
        const build::ToolOutcome made = own_tools::run(own_tools::Tool::Compiler, target, arguments, dir, {{"LIB", ""}, {"INCLUDE", ""}});
        CB_CHECK_EQ(made.out.find(" error C") == std::string::npos ? std::string() : made.out, std::string());
    }
});
