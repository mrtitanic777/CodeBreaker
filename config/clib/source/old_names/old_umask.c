/* umask: the older name of _umask */
#include <io.h>

int __cdecl umask(int may_not) { return _umask(may_not); }
