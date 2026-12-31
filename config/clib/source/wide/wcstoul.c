/* wcstoul: a whole number without sign of any base from a text */
#include <wchar.h>
#define WIDE_TEXT
#include "../numbers/whole.h"

unsigned long __cdecl wcstoul(const wchar_t *text, wchar_t **end, int base) { return _lib_wide_whole_of(text, end, base, 0); }
