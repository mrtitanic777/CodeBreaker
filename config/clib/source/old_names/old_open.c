/* open: the older name of _open */
#include <fcntl.h>
#include <io.h>
#include <stdarg.h>

/* (the last argument is only there with _O_CREAT) */
int __cdecl open(const char *path, int how, ...) {
    va_list more;
    int may;
    va_start(more, how);
    may = how & _O_CREAT ? va_arg(more, int) : 0;
    va_end(more);
    return _open(path, how, may);
}
