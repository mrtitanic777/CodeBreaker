/* _sys_begin _sys_program _sys_say: the versions, the program's name, and its last words */
#include <dos.h>
#include <stdlib.h>
#include "win16.h"

unsigned long __far __pascal GetVersion(void);
unsigned long __far __pascal GetWinFlags(void);
API GetModuleFileName(unsigned module, char __far *to, int size);
void __far __pascal FatalAppExit(unsigned action, const char __far *text);

void __cdecl _sys_begin(void) {
    const unsigned long versions = GetVersion();        /* DOS's in the upper half */
    _osmajor = (unsigned char)(versions >> 24);
    _osminor = (unsigned char)(versions >> 16);
    _osver = _osmajor << 8 | _osminor;
    _osversion = _osminor << 8 | _osmajor;
    _winmajor = (unsigned char)versions;
    _winminor = (unsigned char)(versions >> 8);
    _winver = _winmajor << 8 | _winminor;
    _osmode = _WIN_MODE;
    _cpumode = GetWinFlags() & 1 ? _PROT_MODE : _REAL_MODE;
}

size_t __cdecl _sys_program(char *to, size_t size) {
    char name[261];
    return _int21_give(to, size, name, (size_t)GetModuleFileName(_win16_program, name, sizeof(name)));
}

/* A box, for there is no error output. The program ends when it is read, and all that call this want that. */
void __cdecl _sys_say(const char *text) { FatalAppExit(0, text); }
