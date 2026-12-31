/* spawnvp: the older name of _spawnvp */
#include <process.h>

int __cdecl spawnvp(int mode, const char *path, const char *const *words) { return _spawnvp(mode, path, words); }
