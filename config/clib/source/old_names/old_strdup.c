/* strdup: the older name of _strdup */
#include <string.h>

char *__cdecl strdup(const char *text) { return _strdup(text); }
