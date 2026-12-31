/* dup2: the older name of _dup2 */
#include <io.h>

int __cdecl dup2(int file, int as) { return _dup2(file, as); }
