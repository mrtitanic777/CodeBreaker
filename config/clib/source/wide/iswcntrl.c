/* iswcntrl: is it a control character */
#include <wchar.h>
#include <ctype.h>

int __cdecl iswcntrl(wint_t c) { return _isctype(c, _CONTROL); }
