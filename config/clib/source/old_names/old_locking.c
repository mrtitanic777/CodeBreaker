/* locking: the older name of _locking */
#include <io.h>

int __cdecl locking(int file, int how, long count) { return _locking(file, how, count); }
