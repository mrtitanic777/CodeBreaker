/* spawnv: the older name of _spawnv */
#include <process.h>

int __cdecl spawnv(int mode, const char *path, const char *const *words) { return _spawnv(mode, path, words); }
