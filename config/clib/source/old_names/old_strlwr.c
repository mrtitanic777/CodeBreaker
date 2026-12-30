/* strlwr: the older name of _strlwr */
#include <string.h>

char *__cdecl strlwr(char *text) { return _strlwr(text); }
