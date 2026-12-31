/* iswprint: can it be printed */
#include <wchar.h>
#include <ctype.h>

int __cdecl iswprint(wint_t c) { return _isctype(c, _BLANK | _PUNCT | _UPPER | _LOWER | _DIGIT); }
