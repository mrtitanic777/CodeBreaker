/* mblen: how many bytes a character has */
#include <stddef.h>
#include <stdlib.h>

int __cdecl mblen(const char *text, size_t count) { return text == 0 || count == 0 || *text == 0 ? 0 : 1; }
