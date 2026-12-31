/* iswlower: is it a small letter */
#include <wchar.h>
#include <ctype.h>

int __cdecl iswlower(wint_t c) { return _isctype(c, _LOWER); }
