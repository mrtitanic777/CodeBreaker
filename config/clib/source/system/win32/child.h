/* child.h -- programs that a program for Windows starts. */
#ifndef CHILD_H
#define CHILD_H

#include "win32.h"

typedef struct {
    HANDLE hProcess, hThread;
    DWORD dwProcessId, dwThreadId;
} PROCESS_INFORMATION;
API BOOL SYSTEM CloseHandle(HANDLE handle);

/* `path` null: the first word of `line`. `environment` null: that of this program. Only made.hProcess is still open afterwards. */
int __cdecl _win32_child(const char *path, char *line, char *environment, DWORD how, PROCESS_INFORMATION *made);
/* It ends; its exit code goes to `code`. */
int __cdecl _win32_wait(HANDLE process, int *code);

#endif
