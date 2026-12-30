/* strnicmp: the older name of _strnicmp */
#include <string.h>

int __cdecl strnicmp(const char *a, const char *b, size_t count) { return _strnicmp(a, b, count); }
