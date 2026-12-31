/* _lib_none_long _lib_endless_long _lib_nothing_long _lib_whole_kind_long: numbers that are none, and whole ones */
#define LONG_NUMBERS
#include "../../../math/numbers.h"

static real made(unsigned long high, unsigned top) {
    union bits b;
    b.in.words[0] = 0;
    b.in.words[1] = high;
    b.in.top = top;
    return b.value;
}

real __cdecl _lib_none(void) { return made(0xc0000000UL, 0xffffU); }
real __cdecl _lib_endless(int is_negative) { return made(0x80000000UL, is_negative ? 0xffffU : 0x7fffU); }
real __cdecl _lib_nothing(int is_negative) { return made(0, is_negative ? 0x8000U : 0); }

int __cdecl _lib_whole_kind(real value) {
    if (_lib_x_down(value) != value) return 0;
    value /= 2;
    return _lib_x_down(value) == value ? 2 : 1;
}
