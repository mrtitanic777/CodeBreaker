/* __toascii: the lowest seven bits */
#include <ctype.h>

int __cdecl __toascii(int c) { return c & 0x7f; }
