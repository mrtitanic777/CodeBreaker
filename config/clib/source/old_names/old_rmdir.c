/* rmdir: the older name of _rmdir */
#include <direct.h>

int __cdecl rmdir(const char *path) { return _rmdir(path); }
