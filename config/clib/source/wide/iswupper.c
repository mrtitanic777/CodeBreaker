/* iswupper: is it a large letter */
#include <wchar.h>
#include <ctype.h>

int __cdecl iswupper(wint_t c) { return _isctype(c, _UPPER); }
