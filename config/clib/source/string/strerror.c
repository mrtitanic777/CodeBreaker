/* strerror: an error of errno in words */
#include <stdlib.h>
#include <string.h>

char *__cdecl strerror(int error) { return _sys_errlist[error < 0 || error > _sys_nerr ? _sys_nerr : error]; }
