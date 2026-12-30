/* strerror: an error of errno in words */
#include <stdlib.h>
#include <string.h>

char *__cdecl strerror(int error) { return _sys_errlist[error < 0 || error >= _sys_nerr ? 15 : error]; }        /* (15: unknown) */
