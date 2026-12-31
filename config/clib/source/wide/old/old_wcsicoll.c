/* wcsicoll: the older name of _wcsicoll */
#include <wchar.h>

int __cdecl wcsicoll(const wchar_t *a, const wchar_t *b) { return _wcsicoll(a, b); }
