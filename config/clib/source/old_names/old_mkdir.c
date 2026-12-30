/* mkdir: the older name of _mkdir */
#include <direct.h>

int __cdecl mkdir(const char *path) { return _mkdir(path); }
