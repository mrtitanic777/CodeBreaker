/* vsprintf: sprintf with the values as a va_list */
#include <stdio.h>
#include "format.h"

int __cdecl vsprintf(char *to, const char *format, va_list more) { return _lib_format_memory(to, (size_t)-1, format, more); }
