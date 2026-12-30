/* sopen: the older name of _sopen */
#include <fcntl.h>
#include <io.h>
#include <stdarg.h>

/* (the last argument is only there with _O_CREAT) */
int __cdecl sopen(const char *path, int how, int share, ...) {
    va_list more;
    int may;
    va_start(more, share);
    may = how & _O_CREAT ? va_arg(more, int) : 0;
    va_end(more);
    return _sopen(path, how, share, may);
}
