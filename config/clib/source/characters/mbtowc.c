/* mbtowc: a character made a wide one */
#include <stddef.h>
#include <stdlib.h>

int __cdecl mbtowc(wchar_t *to, const char *text, size_t count) {
    if (text == 0 || count == 0) return 0;
    if (to != 0) *to = (unsigned char)*text;
    return *text != 0;
}
