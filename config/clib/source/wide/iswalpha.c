/* iswalpha: is it a letter */
#include <wchar.h>
#include <ctype.h>

int __cdecl iswalpha(wint_t c) { return _isctype(c, _UPPER | _LOWER); }
