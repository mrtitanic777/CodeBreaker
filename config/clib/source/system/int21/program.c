/* _osver _osversion _osmajor _osminor _winver _winmajor _winminor _osmode _cpumode _sys_exit _sys_number _sys_command_line _sys_environment _sys_set_variable _int21_give _int21_environment _int21_length: the program */
#include <stdlib.h>
#include "int21.h"

unsigned __near _osver = 0, __near _osversion = 0, __near _winver = 0;
unsigned char __near _osmajor = 0, __near _osminor = 0, __near _winmajor = 0, __near _winminor = 0;
unsigned char __near _osmode = _DOS_MODE, __near _cpumode = _REAL_MODE;

void __cdecl _sys_exit(int code) { _int21_short(0x4c00 | (code & 0xff), 0, 0, 0, 0); }
int __cdecl _sys_number(void) { return (int)_psp; }

size_t __cdecl _int21_give(char *to, size_t size, const char __far *from, size_t length) {
    size_t i;
    if (length < size) {
        for (i = 0; i < length; ++i) to[i] = from[i];
        to[length] = 0;
    }
    return length + 1;
}

const char __far *__cdecl _int21_environment(void) {
    const unsigned segment = *(const unsigned __far *)FAR_POINTER(_psp, 0x2c);
    return segment == 0 ? "" : FAR_POINTER(segment, 0);
}

size_t __cdecl _int21_length(const char __far *all) {
    size_t length = 0;
    while (all[length] != 0)
        while (all[length++] != 0) {}
    return length;
}

size_t __cdecl _sys_command_line(char *to, size_t size) {
    const char __far *line = FAR_POINTER(_psp, 0x80);
    return _int21_give(to, size, line + 1, (size_t)(unsigned char)line[0]);
}

size_t __cdecl _sys_environment(char *to, size_t size) {
    const char __far *all = _int21_environment();
    return _int21_give(to, size, all, _int21_length(all));
}

/* (a program that this one starts gets _environ as it is then) */
int __cdecl _sys_set_variable(const char *name, size_t length, const char *value) { return name == 0 || value == 0 || length == 0 ? 87 : 0; }
