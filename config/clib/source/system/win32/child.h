/* child.h -- programs that a program for Windows starts. */
#ifndef CHILD_H
#define CHILD_H

#include "win32.h"

typedef struct {
    HANDLE hProcess, hThread;
    DWORD dwProcessId, dwThreadId;
} PROCESS_INFORMATION;
typedef struct {
    DWORD cb;
    char *lpReserved, *lpDesktop, *lpTitle;
    DWORD dwX, dwY, dwXSize, dwYSize, dwXCountChars, dwYCountChars, dwFillAttribute, dwFlags;
    unsigned short wShowWindow, cbReserved2;
    unsigned char *lpReserved2;
    HANDLE hStdInput, hStdOutput, hStdError;
} STARTUPINFO;
API BOOL SYSTEM CloseHandle(HANDLE handle);

/* What a child is told of the open files, for lpReserved2 and cbReserved2; null: nothing. _sys_release takes it back. */
unsigned char *__cdecl _win32_files_for_child(int is_detached, unsigned short *size);

/* `path` null: the first word of `line`. `environment` null: that of this program. Only made.hProcess is still open afterwards. */
int __cdecl NAMED(_win32_child, _win32_wide_child)(const character *path, character *line, character *environment, DWORD how, PROCESS_INFORMATION *made);
/* It ends; its exit code goes to `code`. */
int __cdecl _win32_wait(HANDLE process, int *code);

#endif
