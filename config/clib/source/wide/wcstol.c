/* wcstol: a whole number of any base from a text */
#include <wchar.h>
#define WIDE_TEXT
#include "../numbers/whole.h"

long __cdecl wcstol(const wchar_t *text, wchar_t **end, int base) { return (long)_lib_wide_whole_of(text, end, base, 1); }
