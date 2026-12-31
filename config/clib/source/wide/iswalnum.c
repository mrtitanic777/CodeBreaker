/* iswalnum: is it a letter or a digit */
#include <wchar.h>
#include <ctype.h>

int __cdecl iswalnum(wint_t c) { return _isctype(c, _UPPER | _LOWER | _DIGIT); }
