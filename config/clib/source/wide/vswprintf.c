/* vswprintf: swprintf with the values as a va_list */
#include <stdio.h>
#include <wchar.h>
#define WIDE_TEXT
#include "../format/format.h"

int __cdecl vswprintf(wchar_t *to, const wchar_t *format, va_list more) { return _lib_wide_format_memory(to, (size_t)-1, format, more); }
