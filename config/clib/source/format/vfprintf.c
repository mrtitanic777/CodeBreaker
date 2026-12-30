/* vfprintf: fprintf with the values as a va_list */
#include <stdio.h>
#include "format.h"

int __cdecl vfprintf(FILE *stream, const char *format, va_list more) { return _lib_format_stream(stream, format, more); }
