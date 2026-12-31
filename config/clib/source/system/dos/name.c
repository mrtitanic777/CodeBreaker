/* _sys_begin _sys_program _sys_say: the version, the program's name, and its last words */
#include <dos.h>
#include <stdlib.h>
#include <string.h>
#include "../int21/int21.h"

void __cdecl _sys_begin(void) {
    unsigned version;
    _int21_short(0x3000, 0, 0, 0, &version);
    _osmajor = (unsigned char)version;
    _osminor = (unsigned char)(version >> 8);
    _osver = _osmajor << 8 | _osminor;
    _osversion = _osminor << 8 | _osmajor;
}

/* The name stands behind the environment and a number, from DOS 3 on. */
size_t __cdecl _sys_program(char *to, size_t size) {
    const char __far *all = _int21_environment(), __far *name = all + _int21_length(all);
    size_t length = 0;
    if (_osmajor < 3 || SEGMENT_OF(all) == SEGMENT_OF("")) return _int21_give(to, size, "", 0);
    if (name == all && name[1] == 0) ++name;    /* (an empty environment has two zeros) */
    name += 3;
    while (name[length] != 0) ++length;
    return _int21_give(to, size, name, length);
}

void __cdecl _sys_say(const char *text) {
    unsigned written;
    _int21_at(0x4000, 2, strlen(text), text, &written);
}
