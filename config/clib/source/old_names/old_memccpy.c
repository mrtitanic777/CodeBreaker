/* memccpy: the older name of _memccpy */
#include <string.h>

void *__cdecl memccpy(void *to, const void *from, int last, unsigned int count) { return _memccpy(to, from, last, count); }
