/* win32.h -- the parts of KERNEL32 that are used, declared here so that the library needs no windows.h. */
#ifndef WIN32_H
#define WIN32_H

#include "../../character.h"
#include "../../library.h"

#define SYSTEMS(name) NAMED(name##A, name##W)       /* a function of KERNEL32 that has a text among its arguments */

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
/* The heap of malloc; null: nothing was taken yet. */
extern HANDLE _win32_heap;
/* What was typed behind the program's name. */
character *__cdecl NAMED(_win32_command_line, _win32_wide_command_line)(void);
/* When a DLL is left and the program goes on. */
void __cdecl _win32_end_heap(void);
void __cdecl _win32_end_threads(void);
/* The program ends, and Windows stopped all other threads wherever they were: no lock is waited for any more. */
void __cdecl _win32_be_alone(void);
/* `ok`: what a function of Windows gave. */
#define RESULT(ok) ((ok) ? 0 : _win32_error())

void __cdecl _win32_time(const FILETIME *from, struct sys_time *to);

#endif
