/* isalpha isupper islower isdigit isxdigit isspace ispunct isalnum isprint isgraph iscntrl toupper tolower _toupper _tolower __isascii __toascii __iscsymf __iscsym _isctype _ctype _pctype __mb_cur_max: kinds of characters */
#include <ctype.h>

#define C _CONTROL
#define S (_CONTROL | _SPACE)
#define P _PUNCT
#define D (_DIGIT | _HEX)
#define U _UPPER
#define L _LOWER
#define X (_UPPER | _HEX)
#define Y (_LOWER | _HEX)

/* (objects made with Microsoft's header look in here themselves) */
unsigned short _ctype[257] = {
    0,
    C, C, C, C, C, C, C, C, C, S, S, S, S, S, C, C, C, C, C, C, C, C, C, C, C, C, C, C, C, C, C, C,
    _SPACE | _BLANK, P, P, P, P, P, P, P, P, P, P, P, P, P, P, P, D, D, D, D, D, D, D, D, D, D, P, P, P, P, P, P,
    P, X, X, X, X, X, X, U, U, U, U, U, U, U, U, U, U, U, U, U, U, U, U, U, U, U, U, P, P, P, P, P,
    P, Y, Y, Y, Y, Y, Y, L, L, L, L, L, L, L, L, L, L, L, L, L, L, L, L, L, L, L, L, P, P, P, P, C,
};
unsigned short *_pctype = _ctype + 1;
int __mb_cur_max = 1;

int __cdecl _isctype(int c, int kinds) { return c < -1 || c > 255 ? 0 : _pctype[c] & kinds; }

int __cdecl isalpha(int c) { return _isctype(c, _UPPER | _LOWER); }
int __cdecl isupper(int c) { return _isctype(c, _UPPER); }
int __cdecl islower(int c) { return _isctype(c, _LOWER); }
int __cdecl isdigit(int c) { return _isctype(c, _DIGIT); }
int __cdecl isxdigit(int c) { return _isctype(c, _HEX); }
int __cdecl isspace(int c) { return _isctype(c, _SPACE); }
int __cdecl ispunct(int c) { return _isctype(c, _PUNCT); }
int __cdecl isalnum(int c) { return _isctype(c, _UPPER | _LOWER | _DIGIT); }
int __cdecl isprint(int c) { return _isctype(c, _BLANK | _PUNCT | _UPPER | _LOWER | _DIGIT); }
int __cdecl isgraph(int c) { return _isctype(c, _PUNCT | _UPPER | _LOWER | _DIGIT); }
int __cdecl iscntrl(int c) { return _isctype(c, _CONTROL); }

int __cdecl _toupper(int c) { return c - 'a' + 'A'; }
int __cdecl _tolower(int c) { return c - 'A' + 'a'; }
int __cdecl toupper(int c) { return islower(c) ? _toupper(c) : c; }
int __cdecl tolower(int c) { return isupper(c) ? _tolower(c) : c; }

int __cdecl __isascii(int c) { return (unsigned)c < 0x80; }
int __cdecl __toascii(int c) { return c & 0x7f; }
int __cdecl __iscsymf(int c) { return isalpha(c) || c == '_'; }
int __cdecl __iscsym(int c) { return isalnum(c) || c == '_'; }
