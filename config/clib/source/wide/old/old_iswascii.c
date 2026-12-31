/* iswascii: is it a character of ASCII */
#include <wchar.h>

int __cdecl iswascii(wint_t c) { return c < 0x80; }
