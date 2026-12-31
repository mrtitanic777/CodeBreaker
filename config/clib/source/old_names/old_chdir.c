/* chdir: the older name of _chdir */
#include <direct.h>

int __cdecl chdir(const char *path) { return _chdir(path); }
