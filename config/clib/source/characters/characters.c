/* _isctype _toupper _tolower _ctype _pctype __mb_cur_max: kinds of characters */
#include <ctype.h>

#define C _CONTROL
#define S (_CONTROL | _SPACE)
#define P _PUNCT
#define D (_DIGIT | _HEX)
#define U _UPPER
#define L _LOWER
#define X (_UPPER | _HEX)
#define Y (_LOWER | _HEX)

/* (objects made with Microsoft's headers look in here themselves: in 16 bits it was of characters) */
#ifdef _LIB_16
typedef unsigned char kinds_of_one;
#else
typedef unsigned short kinds_of_one;
#endif
kinds_of_one _LIB_NEAR _ctype[257] = {
    0,
    C, C, C, C, C, C, C, C, C, S, S, S, S, S, C, C, C, C, C, C, C, C, C, C, C, C, C, C, C, C, C, C,
    _SPACE | _BLANK, P, P, P, P, P, P, P, P, P, P, P, P, P, P, P, D, D, D, D, D, D, D, D, D, D, P, P, P, P, P, P,
    P, X, X, X, X, X, X, U, U, U, U, U, U, U, U, U, U, U, U, U, U, U, U, U, U, U, U, P, P, P, P, P,
    P, Y, Y, Y, Y, Y, Y, L, L, L, L, L, L, L, L, L, L, L, L, L, L, L, L, L, L, L, L, P, P, P, P, C,
};
kinds_of_one *_pctype = _ctype + 1;
int __mb_cur_max = 1;

int __cdecl _isctype(int c, int kinds) { return c < -1 || c > 255 ? 0 : _ctype[c + 1] & kinds; }

int __cdecl _toupper(int c) { return c - 'a' + 'A'; }
int __cdecl _tolower(int c) { return c - 'A' + 'a'; }
