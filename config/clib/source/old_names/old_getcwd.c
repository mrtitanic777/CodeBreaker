/* getcwd: the older name of _getcwd */
#include <direct.h>

char *__cdecl getcwd(char *to, int size) { return _getcwd(to, size); }
