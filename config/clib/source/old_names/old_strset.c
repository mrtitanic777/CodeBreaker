/* strset: the older name of _strset */
#include <string.h>

char *__cdecl strset(char *text, int c) { return _strset(text, c); }
