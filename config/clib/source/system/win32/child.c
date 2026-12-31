/* _win32_child _win32_wait: a program that this one starts */
#include <string.h>
#include "child.h"

typedef struct {
    DWORD cb;
    char *lpReserved, *lpDesktop, *lpTitle;
    DWORD dwX, dwY, dwXSize, dwYSize, dwXCountChars, dwYCountChars, dwFillAttribute, dwFlags;
    unsigned short wShowWindow, cbReserved2;
    unsigned char *lpReserved2;
    HANDLE hStdInput, hStdOutput, hStdError;
} STARTUPINFO;

API BOOL SYSTEM CreateProcessA(const char *program, char *line, SECURITY_ATTRIBUTES *process, SECURITY_ATTRIBUTES *thread, BOOL inherits, DWORD how, void *environment, const char *folder,
                               STARTUPINFO *start, PROCESS_INFORMATION *made);
API DWORD SYSTEM WaitForSingleObject(HANDLE object, DWORD milliseconds);
API BOOL SYSTEM GetExitCodeProcess(HANDLE process, DWORD *code);

int __cdecl _win32_child(const char *path, char *line, char *environment, DWORD how, PROCESS_INFORMATION *made) {
    STARTUPINFO start;
    memset(&start, 0, sizeof(start));
    start.cb = sizeof(start);
    if (!CreateProcessA(path, line, 0, 0, 1, how, environment, 0, &start, made)) return _win32_error();
    CloseHandle(made->hThread);
    return 0;
}

int __cdecl _win32_wait(HANDLE process, int *code) {
    DWORD result;
    int error;
    if (WaitForSingleObject(process, 0xffffffffUL) == 0xffffffffUL) return _win32_error();
    error = RESULT(GetExitCodeProcess(process, &result));
    *code = (int)result;
    return error;
}
