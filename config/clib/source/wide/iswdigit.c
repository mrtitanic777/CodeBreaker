/* iswdigit: is it a digit */
#include <wchar.h>
#include <ctype.h>

int __cdecl iswdigit(wint_t c) { return _isctype(c, _DIGIT); }
