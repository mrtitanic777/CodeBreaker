/* iswxdigit: is it a digit of base 16 */
#include <wchar.h>
#include <ctype.h>

int __cdecl iswxdigit(wint_t c) { return _isctype(c, _HEX); }
