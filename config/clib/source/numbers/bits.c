/* _rotl _rotr _lrotl _lrotr _swab: bits turned, bytes in pairs exchanged */
#include <stdlib.h>

#ifdef _MSC_VER
#pragma function(_rotl, _rotr, _lrotl, _lrotr)
#endif

#define BITS (8 * (int)sizeof(unsigned))

unsigned __cdecl _rotl(unsigned number, int by) {
    by &= BITS - 1;
    return by == 0 ? number : number << by | number >> (BITS - by);
}

unsigned __cdecl _rotr(unsigned number, int by) { return _rotl(number, -by); }

unsigned long __cdecl _lrotl(unsigned long number, int by) {
    by &= 31;
    return by == 0 ? number : number << by | number >> (32 - by);
}

unsigned long __cdecl _lrotr(unsigned long number, int by) { return _lrotl(number, -by); }

void __cdecl _swab(char *from, char *to, int count) {
    for (; count > 1; count -= 2, from += 2, to += 2) {
        const char first = from[0];
        to[0] = from[1];
        to[1] = first;
    }
}
