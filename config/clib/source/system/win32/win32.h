/* win32.h -- the parts of KERNEL32 that are used, declared here so that the library needs no windows.h. */
#ifndef WIN32_H
#define WIN32_H

#include "../../library.h"

typedef void *HANDLE;
typedef unsigned long DWORD;
typedef int BOOL;
#define API __declspec(dllimport)
#define SYSTEM __stdcall
#define NO_HANDLE ((HANDLE)-1)

typedef struct {
    unsigned short wYear, wMonth, wDayOfWeek, wDay, wHour, wMinute, wSecond, wMilliseconds;
} SYSTEMTIME;
typedef struct {
    DWORD dwLowDateTime, dwHighDateTime;
} FILETIME;
typedef struct {
    DWORD nLength;
    void *lpSecurityDescriptor;
    BOOL bInheritHandle;
} SECURITY_ATTRIBUTES;

#pragma comment(lib, "kernel32.lib")

/* The last error, as the layer's functions give it: never 0. */
int __cdecl _win32_error(void);
/* `ok`: what a function of Windows gave. */
#define RESULT(ok) ((ok) ? 0 : _win32_error())

void __cdecl _win32_time(const FILETIME *from, struct sys_time *to);

#endif
