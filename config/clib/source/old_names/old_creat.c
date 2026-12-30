/* creat: the older name of _creat */
#include <io.h>

int __cdecl creat(const char *path, int may) { return _creat(path, may); }
