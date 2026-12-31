/* _lib_wide_whole _lib_wide_whole_of _wtoi _wtol: whole numbers from texts of wide characters */
#define WIDE_TEXT
#include "../numbers/whole.c"
#include <wchar.h>

int __cdecl _wtoi(const wchar_t *text) { return (int)_lib_wide_whole(text); }
long __cdecl _wtol(const wchar_t *text) { return _lib_wide_whole(text); }
