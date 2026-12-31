/* iswctype: is it of one of these kinds */
#include <wchar.h>
#include <ctype.h>

/* (in the locale "C" only characters of ASCII are of any) */
int __cdecl iswctype(wint_t c, wctype_t kinds) { return _isctype(c, kinds); }
