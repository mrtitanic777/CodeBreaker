/* WinMainCRTStartup: the start of a program with WinMain */
#include <stdlib.h>
#include "win32.h"

typedef struct {
    DWORD cb;
    char *lpReserved, *lpDesktop, *lpTitle;
    DWORD dwX, dwY, dwXSize, dwYSize, dwXCountChars, dwYCountChars, dwFillAttribute, dwFlags;
    unsigned short wShowWindow, cbReserved2;
    void *lpReserved2;
    HANDLE hStdInput, hStdOutput, hStdError;
} STARTUPINFO;

API void SYSTEM GetStartupInfoA(STARTUPINFO *info);
API HANDLE SYSTEM GetModuleHandleA(const char *name);

int __stdcall WinMain(HANDLE program, HANDLE before, char *line, int show);

void __cdecl WinMainCRTStartup(void) {
    STARTUPINFO info;
    char *line;
    _lib_begin();
    line = _win32_command_line();
    while (*line != 0 && (unsigned char)*line <= ' ') ++line;
    info.dwFlags = 0;
    GetStartupInfoA(&info);
    exit(WinMain(GetModuleHandleA(0), 0, line, info.dwFlags & 1 ? info.wShowWindow : 10));      /* (as the system thinks best) */
}
