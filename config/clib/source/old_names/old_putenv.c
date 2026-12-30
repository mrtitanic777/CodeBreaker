/* putenv: the older name of _putenv */
#include <stdlib.h>

int __cdecl putenv(const char *text) { return _putenv(text); }
