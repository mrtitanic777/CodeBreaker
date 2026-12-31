/* _win32_child _win32_wait: a program that this one starts */
#include <string.h>
#include "child.h"

API BOOL SYSTEM CreateProcessA(const char *program, char *line, SECURITY_ATTRIBUTES *process, SECURITY_ATTRIBUTES *thread, BOOL inherits, DWORD how, void *environment, const char *folder,
                               STARTUPINFO *start, PROCESS_INFORMATION *made);
API DWORD SYSTEM WaitForSingleObject(HANDLE object, DWORD milliseconds);
API BOOL SYSTEM GetExitCodeProcess(HANDLE process, DWORD *code);

int __cdecl _win32_child(const char *path, char *line, char *environment, DWORD how, PROCESS_INFORMATION *made) {
    STARTUPINFO start;
    int error;
    memset(&start, 0, sizeof(start));
    start.cb = sizeof(start);
    start.lpReserved2 = _win32_files_for_child(how != 0, &start.cbReserved2);
    error = RESULT(CreateProcessA(path, line, 0, 0, 1, how, environment, 0, &start, made));
    if (start.lpReserved2 != 0) _sys_release(start.lpReserved2);
    if (error != 0) return error;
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
