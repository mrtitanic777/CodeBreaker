/* wcsnicmp: the older name of _wcsnicmp */
#include <wchar.h>

int __cdecl wcsnicmp(const wchar_t *a, const wchar_t *b, size_t count) { return _wcsnicmp(a, b, count); }
