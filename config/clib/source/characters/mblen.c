/* mblen: how many bytes a character has */
#include <stddef.h>
#include <stdlib.h>

int __cdecl mblen(const char *text, size_t count) {
#ifdef _LIB_16                          /* (the libraries of 32 bits said 0) */
    if (text != 0 && count == 0) return -1;
#endif
    return text == 0 || count == 0 || *text == 0 ? 0 : 1;
}
