/* lseek: the older name of _lseek */
#include <io.h>

long __cdecl lseek(int file, long distance, int from) { return _lseek(file, distance, from); }
