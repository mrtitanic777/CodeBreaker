/* stat: the older name of _stat */
#include <sys/stat.h>

int __cdecl stat(const char *path, struct stat *about) { return _stat(path, (struct _stat *)about); }
