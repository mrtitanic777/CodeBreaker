/* ispunct: is it a sign */
#include <ctype.h>

int __cdecl ispunct(int c) { return _isctype(c, _PUNCT); }
