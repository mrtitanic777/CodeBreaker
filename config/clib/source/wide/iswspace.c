/* iswspace: is it a blank, a tab, the end of a line or the like */
#include <wchar.h>
#include <ctype.h>

int __cdecl iswspace(wint_t c) { return _isctype(c, _SPACE); }
