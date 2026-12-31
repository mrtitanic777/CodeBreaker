/* wcsicmp: the older name of _wcsicmp */
#include <wchar.h>

int __cdecl wcsicmp(const wchar_t *a, const wchar_t *b) { return _wcsicmp(a, b); }
