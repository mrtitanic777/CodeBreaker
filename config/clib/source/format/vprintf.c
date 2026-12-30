/* vprintf: printf with the values as a va_list */
#include <stdio.h>
#include "format.h"

int __cdecl vprintf(const char *format, va_list more) { return _lib_format_stream(stdout, format, more); }
