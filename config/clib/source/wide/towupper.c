/* towupper: the large letter of a small one */
#include <wchar.h>

wchar_t __cdecl towupper(wchar_t c) { return c >= 'a' && c <= 'z' ? (wchar_t)(c - 'a' + 'A') : c; }
