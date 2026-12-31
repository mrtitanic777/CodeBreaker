/* vfwprintf: fwprintf with the values as a va_list */
#include <stdio.h>
#include <wchar.h>
#define WIDE_TEXT
#include "../format/format.h"

int __cdecl vfwprintf(FILE *stream, const wchar_t *format, va_list more) { return _lib_wide_format_stream(stream, format, more); }
