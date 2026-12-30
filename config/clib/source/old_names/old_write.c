/* write: the older name of _write */
#include <io.h>

int __cdecl write(int file, const void *from, unsigned int count) { return _write(file, from, count); }
