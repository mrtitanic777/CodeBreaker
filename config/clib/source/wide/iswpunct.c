/* iswpunct: is it neither letter nor digit nor blank, but to be seen */
#include <wchar.h>
#include <ctype.h>

int __cdecl iswpunct(wint_t c) { return _isctype(c, _PUNCT); }
