/* strcmpi: the older name of _strcmpi */
#include <string.h>

int __cdecl strcmpi(const char *a, const char *b) { return _stricmp(a, b); }
