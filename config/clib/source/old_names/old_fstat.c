/* fstat: the older name of _fstat */
#include <sys/stat.h>

int __cdecl fstat(int file, struct stat *about) { return _fstat(file, (struct _stat *)about); }
