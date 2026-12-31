/* wcsset: the older name of _wcsset */
#include <wchar.h>

wchar_t *__cdecl wcsset(wchar_t *text, wchar_t c) { return _wcsset(text, c); }
