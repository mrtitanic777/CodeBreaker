/* wcsdup: the older name of _wcsdup */
#include <wchar.h>

wchar_t *__cdecl wcsdup(const wchar_t *text) { return _wcsdup(text); }
