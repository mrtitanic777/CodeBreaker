/* toupper: the large letter of a small one */
#include <ctype.h>

int __cdecl toupper(int c) { return _isctype(c, _LOWER) ? c - 'a' + 'A' : c; }
