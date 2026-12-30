/* memicmp: the older name of _memicmp */
#include <string.h>

int __cdecl memicmp(const void *a, const void *b, unsigned int count) { return _memicmp(a, b, count); }
