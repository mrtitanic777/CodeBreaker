/* unlink: the older name of _unlink */
#include <io.h>

int __cdecl unlink(const char *path) { return _unlink(path); }
