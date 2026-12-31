/* wcsupr: the older name of _wcsupr */
#include <wchar.h>

wchar_t *__cdecl wcsupr(wchar_t *text) { return _wcsupr(text); }
