/* _sys_key _sys_key_waits _sys_show _sys_line: the console */
#include "int21.h"

int __cdecl _sys_key(void) {
    ADDRESSED unsigned key;
    _int21_short(0x0700, 0, 0, 0, &key);
    return (int)(key & 0xff);
}

int __cdecl _sys_key_waits(void) {
    ADDRESSED unsigned waits;
    _int21_short(0x0b00, 0, 0, 0, &waits);
    return (waits & 0xff) != 0;
}

int __cdecl _sys_show(char c) {
    _int21_short(0x0200, 0, 0, (unsigned char)c, 0);
    return 1;
}

/* (DOS has its own numbers right before the text) */
int __cdecl _sys_line(char *to, size_t size) {
    ADDRESSED char line[258];
    unsigned i, length;
    if (size == 0) return 0;
    line[0] = (char)(size > 255 ? 255 : size);
    line[1] = 0;
    _int21_at(0x0a00, 0, 0, line, 0);
    length = (unsigned char)line[1];
    for (i = 0; i < length; ++i) to[i] = line[i + 2];
    to[length] = 0;
    return (int)length;
}
