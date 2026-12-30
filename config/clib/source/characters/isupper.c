/* isupper: is it a large letter */
#include <ctype.h>

int __cdecl isupper(int c) { return _isctype(c, _UPPER); }
