/* wide_open.h -- how a stream is opened, in the letters of a mode. */
#ifndef WIDE_OPEN_H
#define WIDE_OPEN_H

#include <stddef.h>

#define MODE_SIZE 16
char *__cdecl _lib_narrow_mode(const wchar_t *mode, char to[MODE_SIZE]);

#endif
