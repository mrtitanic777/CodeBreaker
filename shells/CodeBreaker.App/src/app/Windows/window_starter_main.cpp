// app/Windows/window_starter_main.cpp -- the CodeBreaker.exe a person double-clicks, at the top of a download: it opens the window and has no console.
//
// codebreaker.exe is a console program, so that commands work in a prompt; Windows opens a console for such a program when it is started from
// Explorer, before any of its code runs (from Windows 11 24H2 on cb.manifest says not to). This one is a program for windows, so there is none.
//
//     bin\codebreaker.exe is there       a win64 package: its window is started, with the files dropped on this program
//     CodeBreaker.com is there           a USB stick: that starter (shells/CodeBreaker.Start) finds the build for this computer
//
// On a stick `CodeBreaker decompile FILE` in a prompt is CodeBreaker.com (.com comes before .exe); with .exe typed out, the command is handed on.
// Win32 only, of Windows XP.
#ifndef UNICODE
#define UNICODE
#endif
#include <windows.h>

#include <string>

namespace {

bool is_file(const std::wstring& path) {
    const DWORD attributes = GetFileAttributesW(path.c_str());
    return attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_DIRECTORY) == 0;
}

std::wstring own_folder() {
    std::wstring name(32768, L'\0');
    name.resize(GetModuleFileNameW(nullptr, name.data(), static_cast<DWORD>(name.size())));
    return name.substr(0, name.find_last_of(L'\\') + 1);
}

// This program's command line without its own name.
std::wstring own_arguments() {
    const wchar_t* p = GetCommandLineW();
    bool quoted = false;
    for (; *p != 0 && (quoted || (*p != L' ' && *p != L'\t')); ++p)
        if (*p == L'"') quoted = !quoted;
    while (*p == L' ' || *p == L'\t') ++p;
    return p;
}

// The first argument, without its quotes.
std::wstring first_word(const std::wstring& arguments) {
    if (arguments.starts_with(L"\"")) return arguments.substr(1, arguments.find(L'"', 1) - 1);
    return arguments.substr(0, arguments.find(L' '));
}

int fail(const std::wstring& message) {
    MessageBoxW(nullptr, message.c_str(), L"CodeBreaker", MB_OK | MB_ICONERROR);
    return 1;
}

// Start `program`; its exit code when it is waited for.
bool start(const std::wstring& program, const std::wstring& arguments, DWORD flags, bool wait, DWORD& code) {
    std::wstring command = L"\"" + program + L"\" " + arguments;
    STARTUPINFOW startup{};
    startup.cb = sizeof startup;
    PROCESS_INFORMATION process{};
    if (!CreateProcessW(program.c_str(), command.data(), nullptr, nullptr, wait ? TRUE : FALSE, flags, nullptr, nullptr, &startup, &process)) return false;
    code = 0;
    if (wait) {
        WaitForSingleObject(process.hProcess, INFINITE);
        GetExitCodeProcess(process.hProcess, &code);
    }
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    return true;
}

}  // namespace

int WINAPI WinMain(HINSTANCE, HINSTANCE, LPSTR, int) {
    const std::wstring folder = own_folder(), arguments = own_arguments();
    const std::wstring program = folder + L"bin\\codebreaker.exe", stick = folder + L"CodeBreaker.com";
    const bool files = arguments.empty() || is_file(first_word(arguments));   // nothing, or something dropped on the icon: the window
    const bool package = is_file(program);
    if (!package && !is_file(stick)) return fail(L"The rest of CodeBreaker is not beside this program.\n\nUnzip the whole download, then open CodeBreaker.exe in the folder it makes.");
    DWORD code = 0;
    if (!files) {   // a command: in the prompt it was typed in
        AttachConsole(ATTACH_PARENT_PROCESS);
        if (!start(package ? program : stick, arguments, 0, true, code)) return fail(L"CodeBreaker could not be started.");
        return static_cast<int>(code);
    }
    if (package) {
        if (!start(program, L"app --in-process " + arguments, DETACHED_PROCESS, false, code)) return fail(program + L"\ncould not be started. It needs 64-bit Windows 10 or later; the USB download runs on older ones.");
        return 0;
    }
    if (!start(stick, arguments.empty() ? L"" : L"app --in-process " + arguments, CREATE_NO_WINDOW, arguments.empty(), code) || code != 0)
        return fail(L"CodeBreaker could not be started.\n\nIn a command prompt, CodeBreaker.com --this-computer says what it found.");
    return 0;
}
