/* _sys_key _sys_key_waits _sys_show: the console */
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
