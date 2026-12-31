/* _lib_none _lib_endless _lib_nothing _lib_wrong _lib_checked _lib_whole_kind: what goes wrong in math.h */
#include <errno.h>
#include "numbers.h"

static double made(unsigned long high) {
    union bits b;
    b.words[0] = 0;
    b.words[1] = high;
    return b.value;
}

double __cdecl _lib_none(void) { return made(0xfff80000UL); }
double __cdecl _lib_endless(int is_negative) { return made(is_negative ? 0xfff00000UL : 0x7ff00000UL); }
double __cdecl _lib_nothing(int is_negative) { return made(is_negative ? 0x80000000UL : 0); }

double __cdecl _lib_wrong(int type, char *name, double x, double y, double result) {
    struct _exception e;
    e.type = type;
    e.name = name;
    e.arg1 = x;
    e.arg2 = y;
    e.retval = result;
    if (_matherr(&e) == 0) {
        if (type == _DOMAIN) errno = EDOM;
        else if (type == _SING || type == _OVERFLOW) errno = ERANGE;
    }
    return e.retval;
}

double __cdecl _lib_checked(char *name, double x, double y, double result) {
    union bits b;
    b.value = result;
    if (IS_ENDLESS_OR_NONE(b)) return _lib_wrong(_OVERFLOW, name, x, y, result);
    if ((b.words[1] & 0x7ff00000UL) == 0) return _lib_wrong(_UNDERFLOW, name, x, y, result);
    return result;
}

int __cdecl _lib_whole_kind(double value) {
    union bits b;
    int behind;                         /* so many bits of the number are behind the point */
    b.value = value;
    if ((b.words[1] & 0x7fffffffUL) == 0 && b.words[0] == 0) return 2;
    behind = 1075 - (int)(b.words[1] >> 20 & 0x7ff);
    if (behind <= 0) return behind == 0 && (b.words[0] & 1) ? 1 : 2;
    if (behind > 52) return 0;
    b.words[1] = (b.words[1] & 0xfffffUL) | 0x100000UL;
    if (behind >= 32) {
        if (b.words[0] != 0) return 0;
        b.words[0] = b.words[1];
        behind -= 32;
        b.words[1] = 0;
    }
    if (behind != 0) {
        if (b.words[0] & ((1UL << behind) - 1)) return 0;
        b.words[0] = b.words[0] >> behind | b.words[1] << (32 - behind);
    }
    return b.words[0] & 1 ? 1 : 2;
}
