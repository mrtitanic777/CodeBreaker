/* isgraph: is it what prints */
#include <ctype.h>

int __cdecl isgraph(int c) { return _isctype(c, _PUNCT | _UPPER | _LOWER | _DIGIT); }
