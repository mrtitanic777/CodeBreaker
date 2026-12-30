/* tolower: the small letter of a large one */
#include <ctype.h>

int __cdecl tolower(int c) { return _isctype(c, _UPPER) ? c - 'A' + 'a' : c; }
