/* mktemp: the older name of _mktemp */
#include <io.h>

char *__cdecl mktemp(char *name) { return _mktemp(name); }
