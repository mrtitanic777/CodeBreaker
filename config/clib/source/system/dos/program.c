/* _osmajor _osminor _sys_begin _sys_exit _sys_number _sys_program _sys_command_line _sys_environment _sys_set_variable _sys_say: the program */
#include <stdlib.h>
#include <string.h>
#include "../int21/int21.h"

unsigned char __near _osmajor = 0, __near _osminor = 0;

void __cdecl _sys_begin(void) {
    unsigned version;
    _int21_short(0x3000, 0, 0, 0, &version);
    _osmajor = (unsigned char)version;
    _osminor = (unsigned char)(version >> 8);
}

void __cdecl _sys_exit(int code) { _int21_short(0x4c00 | (code & 0xff), 0, 0, 0, 0); }
int __cdecl _sys_number(void) { return (int)_psp; }

/* Copies as much as there is room for, with a 0 behind it; how much there is. */
static size_t give(char *to, size_t size, const char __far *from, size_t length) {
    size_t i;
    if (length < size) {
        for (i = 0; i < length; ++i) to[i] = from[i];
        to[length] = 0;
    }
    return length + 1;
}

static const char __far *environment(void) {
    const unsigned segment = *(const unsigned __far *)FAR_POINTER(_psp, 0x2c);
    return segment == 0 ? "" : FAR_POINTER(segment, 0);
}

static size_t length_of(const char __far *all) {
    size_t length = 0;
    while (all[length] != 0)
        while (all[length++] != 0) {}
    return length;
}

/* Its name stands behind the environment and a number, from DOS 3 on. */
size_t __cdecl _sys_program(char *to, size_t size) {
    const char __far *name = environment();
    size_t length = 0;
    if (_osmajor < 3 || *(const unsigned __far *)FAR_POINTER(_psp, 0x2c) == 0) return give(to, size, "", 0);
    name += length_of(name);
    if (name[1] == 0 && name == environment()) ++name;       /* (an empty one has two zeros) */
    name += 3;
    while (name[length] != 0) ++length;
    return give(to, size, name, length);
}

size_t __cdecl _sys_command_line(char *to, size_t size) {
    const char __far *line = FAR_POINTER(_psp, 0x80);
    return give(to, size, line + 1, (size_t)(unsigned char)line[0]);
}

size_t __cdecl _sys_environment(char *to, size_t size) {
    const char __far *all = environment();
    return give(to, size, all, length_of(all));
}

/* (a program that this one starts gets _environ as it is then) */
int __cdecl _sys_set_variable(const char *name, size_t length, const char *value) { return name == 0 || value == 0 || length == 0 ? 87 : 0; }

void __cdecl _sys_say(const char *text) {
    unsigned written;
    _int21_at(0x4000, 2, strlen(text), text, &written);
}
