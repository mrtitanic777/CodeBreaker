/* strupr: the older name of _strupr */
#include <string.h>

char *__cdecl strupr(char *text) { return _strupr(text); }
