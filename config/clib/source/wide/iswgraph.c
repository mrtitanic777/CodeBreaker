/* iswgraph: can it be seen */
#include <wchar.h>
#include <ctype.h>

int __cdecl iswgraph(wint_t c) { return _isctype(c, _PUNCT | _UPPER | _LOWER | _DIGIT); }
