/* stricmp: the older name of _stricmp */
#include <string.h>

int __cdecl stricmp(const char *a, const char *b) { return _stricmp(a, b); }
