/* access: the older name of _access */
#include <io.h>

int __cdecl access(const char *path, int how) { return _access(path, how); }
