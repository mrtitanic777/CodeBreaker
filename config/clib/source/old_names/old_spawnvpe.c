/* spawnvpe: the older name of _spawnvpe */
#include <process.h>

int __cdecl spawnvpe(int mode, const char *path, const char *const *words, const char *const *variables) { return _spawnvpe(mode, path, words, variables); }
