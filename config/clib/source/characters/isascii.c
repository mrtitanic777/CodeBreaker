/* __isascii: is it a character of ASCII */
#include <ctype.h>

int __cdecl __isascii(int c) { return (unsigned)c < 0x80; }
