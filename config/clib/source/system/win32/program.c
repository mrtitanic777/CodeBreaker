/* _osver _winver _winmajor _winminor _sys_begin _sys_exit _sys_number _sys_say _win32_error: the program */
#include <stdlib.h>
#include <string.h>
#include "win32.h"

API DWORD SYSTEM GetLastError(void);
API DWORD SYSTEM GetVersion(void);
API void SYSTEM ExitProcess(unsigned code);
API DWORD SYSTEM GetCurrentProcessId(void);
API HANDLE SYSTEM GetStdHandle(DWORD which);
API BOOL SYSTEM WriteFile(HANDLE file, const void *from, DWORD count, DWORD *written, void *overlapped);

int __cdecl _win32_error(void) {
    const DWORD error = GetLastError();
    return error == 0 ? 31 : (int)error;        /* ERROR_GEN_FAILURE */
}

unsigned int _osver = 0, _winver = 0, _winmajor = 0, _winminor = 0;

void __cdecl _sys_begin(void) {
    const DWORD version = GetVersion();
    _winmajor = version & 0xff;
    _winminor = version >> 8 & 0xff;
    _winver = _winmajor << 8 | _winminor;
    _osver = version >> 16 & 0xffff;
}

void __cdecl _sys_exit(int code) { ExitProcess((unsigned)code); }
int __cdecl _sys_number(void) { return (int)GetCurrentProcessId(); }

/* (A program with windows has no error output, as a rule: there nothing is said, as with Microsoft's.) */
void __cdecl _sys_say(const char *text) {
    DWORD written;
    WriteFile(GetStdHandle((DWORD)-12), text, strlen(text), &written, 0);
}
