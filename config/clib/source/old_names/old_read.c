/* read: the older name of _read */
#include <io.h>

int __cdecl read(int file, void *to, unsigned int count) { return _read(file, to, count); }
