/* utime: the older name of _utime */
#include <sys/utime.h>

int __cdecl utime(const char *path, struct utimbuf *times) { return _utime(path, (struct _utimbuf *)times); }
