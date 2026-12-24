// Platform on Windows: running another program.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include "CbPlatform.h"

#include <string>
#include <vector>

namespace {

std::wstring Widen(const char* text) {
    int length = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text, -1, nullptr, 0);
    if (length <= 0) {
        return {};
    }
    std::wstring wide(static_cast<std::size_t>(length), L'\0');
    MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text, -1, wide.data(), length);
    wide.pop_back();
    return wide;
}

// What follows the program's name on this program's command line. The name ends at the first space outside quotes.
std::wstring FindOwnArguments() {
    const wchar_t* text = GetCommandLineW();
    bool quoted = false;
    for (; *text != L'\0' && (quoted || (*text != L' ' && *text != L'\t')); ++text) {
        if (*text == L'"') {
            quoted = !quoted;
        }
    }
    while (*text == L' ' || *text == L'\t') {
        ++text;
    }
    return text;
}

// Ctrl+C is for the program being run: this one waits for it to end.
BOOL WINAPI IgnoreControl(DWORD) {
    return TRUE;
}

}  // namespace

extern "C" CbStatus CB_CALL CbPlatform_RunProgram(const char* program, const char* arguments, uint32_t flags,
                                                  uint32_t* exitCode) {
    const bool detached = (flags & CB_RUN_DETACHED) != 0;
    if (program == nullptr || (exitCode == nullptr && !detached)) {
        return CB_STATUS_INVALID_PARAMETER;
    }
    const std::wstring name = Widen(program);
    if (name.empty()) {
        return CB_STATUS_INVALID_PARAMETER;
    }
    std::wstring command = L"\"" + name + L"\"";
    if (arguments != nullptr && *arguments != '\0') {
        command += L" " + Widen(arguments);
    }
    if ((flags & CB_RUN_OWN_ARGUMENTS) != 0) {
        command += L" " + FindOwnArguments();
    }
    std::vector<wchar_t> writable(command.begin(), command.end());  // CreateProcessW writes into it
    writable.push_back(L'\0');

    STARTUPINFOW startup{};
    startup.cb = sizeof startup;
    PROCESS_INFORMATION process{};
    if (!detached) {
        SetConsoleCtrlHandler(IgnoreControl, TRUE);
    }
    const BOOL started = CreateProcessW(nullptr, writable.data(), nullptr, nullptr, detached ? FALSE : TRUE,
                                        detached ? DETACHED_PROCESS : 0, nullptr, nullptr, &startup, &process);
    const DWORD error = GetLastError();
    if (started) {
        if (!detached) {
            DWORD code = 0;
            WaitForSingleObject(process.hProcess, INFINITE);
            GetExitCodeProcess(process.hProcess, &code);
            *exitCode = code;
        }
        CloseHandle(process.hThread);
        CloseHandle(process.hProcess);
    }
    if (!detached) {
        SetConsoleCtrlHandler(IgnoreControl, FALSE);
    }
    if (started) {
        return CB_STATUS_SUCCESS;
    }
    return error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND ? CB_STATUS_FILE_NOT_FOUND
                                                                          : CB_STATUS_IO_ERROR;
}
