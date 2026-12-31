/* wcsnset: the older name of _wcsnset */
#include <wchar.h>

wchar_t *__cdecl wcsnset(wchar_t *text, wchar_t c, size_t count) { return _wcsnset(text, c, count); }
