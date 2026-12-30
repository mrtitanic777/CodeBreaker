/* _sys_run _sys_set_variable: other programs, and what they find in their environment */
#include <string.h>
#include "win32.h"

typedef struct {
    DWORD cb;
    char *lpReserved, *lpDesktop, *lpTitle;
    DWORD dwX, dwY, dwXSize, dwYSize, dwXCountChars, dwYCountChars, dwFillAttribute, dwFlags;
    unsigned short wShowWindow, cbReserved2;
    unsigned char *lpReserved2;
    HANDLE hStdInput, hStdOutput, hStdError;
} STARTUPINFO;
typedef struct {
    HANDLE hProcess, hThread;
    DWORD dwProcessId, dwThreadId;
} PROCESS_INFORMATION;

API DWORD SYSTEM GetEnvironmentVariableA(const char *name, char *to, DWORD size);
API BOOL SYSTEM SetEnvironmentVariableA(const char *name, const char *value);
API DWORD SYSTEM GetFileAttributesA(const char *path);
API BOOL SYSTEM CreateProcessA(const char *program, char *line, SECURITY_ATTRIBUTES *process, SECURITY_ATTRIBUTES *thread, BOOL inherits, DWORD how, void *environment, const char *folder,
                               STARTUPINFO *start, PROCESS_INFORMATION *made);
API DWORD SYSTEM WaitForSingleObject(HANDLE object, DWORD milliseconds);
API BOOL SYSTEM GetExitCodeProcess(HANDLE process, DWORD *code);
API BOOL SYSTEM CloseHandle(HANDLE handle);

/* COMSPEC, or the interpreter that is found by its name: CMD.EXE, on Windows 95 COMMAND.COM. */
int __cdecl _sys_run(const char *command, int *code) {
    static const char *const names[] = {"cmd.exe", "command.com"};
    char shell[261];
    STARTUPINFO start;
    PROCESS_INFORMATION made;
    DWORD result;
    int i, error = 2;
    DWORD length = GetEnvironmentVariableA("COMSPEC", shell, sizeof(shell));
    if (length == 0 || length >= sizeof(shell)) shell[0] = 0;
    if (command == 0) return shell[0] != 0 && GetFileAttributesA(shell) != 0xffffffffUL ? 0 : 2;
    memset(&start, 0, sizeof(start));
    start.cb = sizeof(start);
    for (i = shell[0] != 0 ? -1 : 0; i < 2; ++i) {
        const char *program = i < 0 ? shell : names[i];
        char *line = _sys_allocate(strlen(program) + strlen(command) + 8, 0);
        if (line == 0) return 8;
        strcpy(line, "\"");
        strcat(line, program);
        strcat(line, "\" /c ");
        strcat(line, command);
        if (CreateProcessA(0, line, 0, 0, 1, 0, 0, 0, &start, &made)) {
            _sys_release(line);
            CloseHandle(made.hThread);
            WaitForSingleObject(made.hProcess, 0xffffffffUL);
            error = RESULT(GetExitCodeProcess(made.hProcess, &result));
            CloseHandle(made.hProcess);
            *code = (int)result;
            return error;
        }
        error = _win32_error();
        _sys_release(line);
    }
    return error;
}

int __cdecl _sys_set_variable(const char *name, size_t length, const char *value) {
    char *copy = _sys_allocate(length + 1, 0);
    int error;
    if (copy == 0) return 8;
    memcpy(copy, name, length);
    copy[length] = 0;
    error = SetEnvironmentVariableA(copy, *value == 0 ? 0 : value) || *value == 0 ? 0 : _win32_error();
    _sys_release(copy);
    return error;
}
