/* isprint: is it what prints, and the blank */
#include <ctype.h>

int __cdecl isprint(int c) { return _isctype(c, _BLANK | _PUNCT | _UPPER | _LOWER | _DIGIT); }
