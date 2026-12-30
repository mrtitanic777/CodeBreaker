/* strnset: the older name of _strnset */
#include <string.h>

char *__cdecl strnset(char *text, int c, size_t count) { return _strnset(text, c, count); }
