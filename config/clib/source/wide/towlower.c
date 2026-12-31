/* towlower: the small letter of a large one */
#include <wchar.h>

wchar_t __cdecl towlower(wchar_t c) { return c >= 'A' && c <= 'Z' ? (wchar_t)(c - 'A' + 'a') : c; }
